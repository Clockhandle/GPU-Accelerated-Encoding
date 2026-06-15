#include "encoder.h"
#include <algorithm>

// dynlink headers provide all CUDA types — do NOT also include <cuda.h>
#include "ffnvcodec/dynlink_loader.h"
#include "ffnvcodec/nvEncodeAPI.h"
#include <dlfcn.h>

// Define the official CUDA signatures for host memory
typedef int (*PFN_cuMemAllocHost)(void** pp, size_t bytesize);
typedef int (*PFN_cuMemFreeHost)(void* p);

#include <nvml.h>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <vector>
#include <thread>
#include <atomic>
#include <cstring>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <queue>

// A simple wrapper for your pinned memory
struct FrameBuffer {
    uint8_t* data = nullptr;
    size_t size = 0;
    bool isEOF = false;
};
// ── NVML GPU utilization polling ────────────────────────────────────────────
struct GpuMonitor {
    std::atomic<bool>   running{false};
    std::atomic<double> avgUtil{0.0};
    nvmlDevice_t        device{};
    std::thread         pollThread;

    void start() {
        if (nvmlInit_v2() != NVML_SUCCESS) return;
        if (nvmlDeviceGetHandleByIndex(0, &device) != NVML_SUCCESS) return;
        running = true;
        pollThread = std::thread([this]() {
            double sum = 0.0; int count = 0;
            while (running) {
                unsigned int util = 0;
                unsigned int samplingPeriod = 0;
                // Query the dedicated NVENC silicon, not the CUDA cores
                if (nvmlDeviceGetEncoderUtilization(device, &util, &samplingPeriod) == NVML_SUCCESS) {
                    sum += util; 
                    ++count;
                }
                // Drop the sleep timer to 50ms since this benchmark is blistering fast
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            avgUtil = count > 0 ? sum / count : 0.0;
        });
    }

    double stop() {
        running = false;
        if (pollThread.joinable()) pollThread.join();
        nvmlShutdown();
        return avgUtil.load();
    }
};

namespace NvencEncoder {

// Minimal NVENC session wrapper
struct NvencSession {
    CudaFunctions*             cuda    = nullptr;
    NvencFunctions*            nvenc   = nullptr;  // only has NvEncodeAPICreateInstance
    NV_ENCODE_API_FUNCTION_LIST api    = {};        // full API function table
    CUcontext                  cuCtx  = nullptr;
    void*                      encoder = nullptr;

    PFN_cuMemAllocHost         cuMemAllocHost = nullptr;
    PFN_cuMemFreeHost          cuMemFreeHost  = nullptr;
    void* cudaLibHandle  = nullptr;

    NvencSession() {
        if (cuda_load_functions(&cuda, nullptr) < 0)
            throw std::runtime_error("NVENC: failed to load CUDA functions");
        if (nvenc_load_functions(&nvenc, nullptr) < 0)
            throw std::runtime_error("NVENC: failed to load NVENC functions");

        // ── Ubuntu/Linux specific dynamic load for missing functions ──
        cudaLibHandle = dlopen("libcuda.so.1", RTLD_LAZY);
        if (cudaLibHandle) {
            cuMemAllocHost = (PFN_cuMemAllocHost)dlsym(cudaLibHandle, "cuMemAllocHost");
            cuMemFreeHost  = (PFN_cuMemFreeHost)dlsym(cudaLibHandle, "cuMemFreeHost");
        }

        // Populate the full NVENC API function table
        api.version = NV_ENCODE_API_FUNCTION_LIST_VER;
        NVENCSTATUS st = nvenc->NvEncodeAPICreateInstance(&api);
        if (st != NV_ENC_SUCCESS)
            throw std::runtime_error("NVENC: NvEncodeAPICreateInstance failed: " + std::to_string(st));

        cuda->cuInit(0);
        CUdevice cuDev;
        cuda->cuDeviceGet(&cuDev, 0);
        cuda->cuCtxCreate(&cuCtx, 0, cuDev);

        NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS sessionParams{};
        sessionParams.version    = NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER;
        sessionParams.deviceType = NV_ENC_DEVICE_TYPE_CUDA;
        sessionParams.device     = cuCtx;
        sessionParams.apiVersion = NVENCAPI_VERSION;
        st = api.nvEncOpenEncodeSessionEx(&sessionParams, &encoder);
        if (st != NV_ENC_SUCCESS)
            throw std::runtime_error("NVENC: OpenEncodeSessionEx failed: " + std::to_string(st));
    }

    ~NvencSession() {
        if (encoder) api.nvEncDestroyEncoder(encoder);
        if (cuCtx)   cuda->cuCtxDestroy(cuCtx);
        if (nvenc)   nvenc_free_functions(&nvenc);
        if (cuda)    cuda_free_functions(&cuda);
        if (cudaLibHandle) dlclose(cudaLibHandle);
    }
};

// ── Shared encode implementation parameterised by codec ─────────────────────
static EncodeResult encodeImpl(const EncodeConfig& cfg,
                               const GUID& codecGuid,
                               const GUID& profileGuid,
                               const std::string& name)
{
    EncodeResult result;
    result.encoderName = name;

    FILE* fin  = fopen(cfg.inputFile.c_str(),  "rb");
    if (!fin)  throw std::runtime_error("NVENC: cannot open input: " + cfg.inputFile);
    FILE* fout = fopen(cfg.outputFile.c_str(), "wb");
    if (!fout) { fclose(fin); throw std::runtime_error("NVENC: cannot open output: " + cfg.outputFile); }

    NvencSession session;
    void* enc = session.encoder;

    // ── Initialize encoder ───────────────────────────────────────────────
    NV_ENC_CONFIG            encConfig{};
    NV_ENC_PRESET_CONFIG presetCfg{};
    presetCfg.version           = NV_ENC_PRESET_CONFIG_VER;
    presetCfg.presetCfg.version = NV_ENC_CONFIG_VER;
    NVENCSTATUS presetSt = session.api.nvEncGetEncodePresetConfigEx(enc, codecGuid,
        NV_ENC_PRESET_P4_GUID, NV_ENC_TUNING_INFO_HIGH_QUALITY, &presetCfg);
    if (presetSt == NV_ENC_SUCCESS) {
        encConfig = presetCfg.presetCfg;
    } else {
        encConfig.version        = NV_ENC_CONFIG_VER;
        encConfig.profileGUID    = profileGuid;
        encConfig.gopLength      = 30;
        encConfig.frameIntervalP = 1;
    }
    // Force no B-frames for predictable async behavior and broad compatibility
    encConfig.frameIntervalP = 1;
    encConfig.gopLength      = 30;
    encConfig.rcParams.rateControlMode = NV_ENC_PARAMS_RC_CONSTQP;
    encConfig.rcParams.constQP         = {(uint32_t)cfg.qp, (uint32_t)cfg.qp, (uint32_t)cfg.qp};

    NV_ENC_INITIALIZE_PARAMS initParams{};
    initParams.version       = NV_ENC_INITIALIZE_PARAMS_VER;
    initParams.encodeGUID    = codecGuid;
    initParams.presetGUID    = NV_ENC_PRESET_P4_GUID;
    initParams.tuningInfo    = NV_ENC_TUNING_INFO_HIGH_QUALITY;
    initParams.encodeWidth   = cfg.width;
    initParams.encodeHeight  = cfg.height;
    initParams.frameRateNum  = cfg.fps;
    initParams.frameRateDen  = 1;
    initParams.enablePTD     = 1;
    initParams.encodeConfig  = &encConfig;

    NVENCSTATUS st = session.api.nvEncInitializeEncoder(enc, &initParams);
    if (st != NV_ENC_SUCCESS)
        throw std::runtime_error("NVENC: InitializeEncoder failed: " + std::to_string(st));

    // ── Allocate double-buffered I/O ─────────────────────────────────────
    // Using 2 input + 2 output buffers lets us keep the GPU pipeline fed
    // while we read the previous frame's bitstream.
    // ── Allocate double-buffered I/O ─────────────────────────────────────
    constexpr int PIPELINE_DEPTH = 2;
    NV_ENC_INPUT_PTR  inputBufs[PIPELINE_DEPTH]{};
    NV_ENC_OUTPUT_PTR outputBufs[PIPELINE_DEPTH]{};

    // 1. Calculate frameSize BEFORE using it
    int frameSize = cfg.width * cfg.height * 3 / 2;

    // 2. Setup Queues
    const int POOL_SIZE = 4;
    std::queue<FrameBuffer> freeQueue;
    std::queue<FrameBuffer> readyQueue;
    std::mutex queueMutex;
    std::condition_variable cvReady;
    std::condition_variable cvFree;

    bool usePinnedMemory = (session.cuMemAllocHost && session.cuMemFreeHost);

    // 3. Allocate the Ring Buffer Pool
    for (int i = 0; i < POOL_SIZE; ++i) {
        FrameBuffer fb;
        fb.size = frameSize;
        if (usePinnedMemory) {
            if (session.cuMemAllocHost((void**)&fb.data, frameSize) != 0) {
                usePinnedMemory = false; // Fallback if allocation fails midway
            }
        }
        // If pinned memory failed or isn't available, fallback to standard heap
        if (!usePinnedMemory) {
            fb.data = new uint8_t[frameSize]; 
        }
        freeQueue.push(fb);
    }

    // 4. Create NVENC Buffers
    for (int i = 0; i < PIPELINE_DEPTH; ++i) {
        NV_ENC_CREATE_INPUT_BUFFER ib{};
        ib.version   = NV_ENC_CREATE_INPUT_BUFFER_VER;
        ib.width     = cfg.width;
        ib.height    = cfg.height;
        ib.bufferFmt = NV_ENC_BUFFER_FORMAT_IYUV;
        session.api.nvEncCreateInputBuffer(enc, &ib);
        inputBufs[i] = ib.inputBuffer;

        NV_ENC_CREATE_BITSTREAM_BUFFER ob{};
        ob.version = NV_ENC_CREATE_BITSTREAM_BUFFER_VER;
        session.api.nvEncCreateBitstreamBuffer(enc, &ob);
        outputBufs[i] = ob.bitstreamBuffer;
    }

    int framesSubmitted = 0;
    int framesEncoded   = 0;

    // Helper: drain one output slot
    auto drainSlot = [&](int slot) {
        NV_ENC_LOCK_BITSTREAM lockBs{};
        lockBs.version         = NV_ENC_LOCK_BITSTREAM_VER;
        lockBs.outputBitstream = outputBufs[slot];
        // doNotWait=0 → block until the frame is ready
        lockBs.doNotWait       = 0;
        NVENCSTATUS s = session.api.nvEncLockBitstream(enc, &lockBs);
        if (s == NV_ENC_SUCCESS) {
            fwrite(lockBs.bitstreamBufferPtr, 1, lockBs.bitstreamSizeInBytes, fout);
            result.outputBytes += lockBs.bitstreamSizeInBytes;
            session.api.nvEncUnlockBitstream(enc, outputBufs[slot]);
            ++framesEncoded;
        }
    };

    GpuMonitor monitor;
    monitor.start();

    // ── Launch the Background Disk Reader Thread ─────────────────────────
    std::thread readerThread([&]() {
        while (true) {
            FrameBuffer fb;
            
            // Wait for an empty buffer to use
            {
                std::unique_lock<std::mutex> lock(queueMutex);
                cvFree.wait(lock, [&]{ return !freeQueue.empty(); });
                fb = freeQueue.front();
                freeQueue.pop();
            }

            // Read from disk without blocking the GPU
            size_t bytesRead = fread(fb.data, 1, frameSize, fin);
            fb.isEOF = (bytesRead == 0);

            // Push to ready queue and wake up the encoder
            {
                std::lock_guard<std::mutex> lock(queueMutex);
                readyQueue.push(fb);
            }
            cvReady.notify_one();

            if (fb.isEOF) break;
        }
    });

    auto t0 = std::chrono::high_resolution_clock::now();

    // ── New Async Encode loop ────────────────────────────────────────────
    while (cfg.frameCount == 0 || framesSubmitted < cfg.frameCount) {
        FrameBuffer fb;

        // Instantly grab the next ready frame from RAM
        {
            std::unique_lock<std::mutex> lock(queueMutex);
            cvReady.wait(lock, [&]{ return !readyQueue.empty(); });
            fb = readyQueue.front();
            readyQueue.pop();
        }

        if (fb.isEOF) break; // Reached end of file

        int slot = framesSubmitted % PIPELINE_DEPTH;

        if (framesSubmitted >= PIPELINE_DEPTH)
            drainSlot(slot);

        // Upload YUV into input buffer
        NV_ENC_LOCK_INPUT_BUFFER lockIn{};
        lockIn.version     = NV_ENC_LOCK_INPUT_BUFFER_VER;
        lockIn.inputBuffer = inputBufs[slot];
        session.api.nvEncLockInputBuffer(enc, &lockIn);
        
        // Use fb.data instead of yuvBuf
        uint8_t* src = fb.data; 
        uint8_t* dst = static_cast<uint8_t*>(lockIn.bufferDataPtr);
        uint32_t pitch = lockIn.pitch;
        
        for (int row = 0; row < cfg.height; ++row)
            memcpy(dst + row * pitch, src + row * cfg.width, cfg.width);
        
        src += cfg.width * cfg.height;
        dst += pitch * cfg.height;
        int uvHeight = cfg.height / 2, uvWidth = cfg.width / 2;
        
        for (int row = 0; row < uvHeight; ++row)
            memcpy(dst + row * (pitch / 2), src + row * uvWidth, uvWidth);
        
        src += uvWidth * uvHeight;
        dst += (pitch / 2) * uvHeight;
        
        for (int row = 0; row < uvHeight; ++row)
            memcpy(dst + row * (pitch / 2), src + row * uvWidth, uvWidth);
            
        session.api.nvEncUnlockInputBuffer(enc, inputBufs[slot]);

        // Submit frame to encoder
        NV_ENC_PIC_PARAMS picParams{};
        picParams.version         = NV_ENC_PIC_PARAMS_VER;
        picParams.inputBuffer     = inputBufs[slot];
        picParams.outputBitstream = outputBufs[slot];
        picParams.inputWidth      = cfg.width;
        picParams.inputHeight     = cfg.height;
        picParams.inputPitch      = pitch;
        picParams.bufferFmt       = NV_ENC_BUFFER_FORMAT_IYUV;
        picParams.pictureStruct   = NV_ENC_PIC_STRUCT_FRAME;
        picParams.inputTimeStamp  = framesSubmitted;
        session.api.nvEncEncodePicture(enc, &picParams);

        // Recycle the buffer back to the reader thread
        {
            std::lock_guard<std::mutex> lock(queueMutex);
            freeQueue.push(fb);
        }
        cvFree.notify_one();

        ++framesSubmitted;
    }

    // IMPORTANT: Wait for the background thread to finish before exiting
    readerThread.join();

    // ── Flush: drain remaining buffered frames ───────────────────────────
    // Drain any slots submitted but not yet drained
    int toDrain = std::min(framesSubmitted, PIPELINE_DEPTH);
    // Send EOS signal
    NV_ENC_PIC_PARAMS flushParams{};
    flushParams.version        = NV_ENC_PIC_PARAMS_VER;
    flushParams.encodePicFlags = NV_ENC_PIC_FLAG_EOS;
    session.api.nvEncEncodePicture(enc, &flushParams);
    // Now drain all outstanding slots in submission order
    int drainStart = (framesSubmitted < PIPELINE_DEPTH)
                     ? 0
                     : (framesSubmitted % PIPELINE_DEPTH);
    for (int i = 0; i < toDrain; ++i)
        drainSlot((drainStart + i) % PIPELINE_DEPTH);

    auto t1 = std::chrono::high_resolution_clock::now();
    result.gpuUtilPct = monitor.stop();

    for (int i = 0; i < PIPELINE_DEPTH; ++i) {
        session.api.nvEncDestroyInputBuffer(enc, inputBufs[i]);
        session.api.nvEncDestroyBitstreamBuffer(enc, outputBufs[i]);
    }
    // ── Destroy Buffer Pool ──────────────────────────────────────────────
    auto freeBufferPool = [&](std::queue<FrameBuffer>& q) {
        while (!q.empty()) {
            FrameBuffer fb = q.front();
            q.pop();
            if (fb.data) {
                if (usePinnedMemory) session.cuMemFreeHost(fb.data);
                else delete[] fb.data;
            }
        }
    };
    
    freeBufferPool(freeQueue);
    freeBufferPool(readyQueue);

    fclose(fin);
    fclose(fout);

    result.framesEncoded = framesEncoded;
    result.encodeTimeMs  = std::chrono::duration<double, std::milli>(t1 - t0).count();
    result.fps           = framesEncoded / (result.encodeTimeMs / 1000.0);

    return result;
}

EncodeResult encodeH264(const EncodeConfig& cfg) {
    return encodeImpl(cfg, NV_ENC_CODEC_H264_GUID, NV_ENC_H264_PROFILE_HIGH_GUID, "NVENC-H264");
}

EncodeResult encodeH265(const EncodeConfig& cfg) {
    return encodeImpl(cfg, NV_ENC_CODEC_HEVC_GUID, NV_ENC_HEVC_PROFILE_MAIN_GUID, "NVENC-H265");
}

} // namespace NvencEncoder
