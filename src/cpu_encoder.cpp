#include "encoder.h"

#include <x264.h>
#include <x265.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <queue>

struct FrameBuffer {
    uint8_t* data = nullptr;
    size_t size = 0;
    bool isEOF = false;
};

namespace CpuEncoder {

EncodeResult encodeH264(const EncodeConfig& cfg) {
    EncodeResult result;
    result.encoderName = "CPU-x264";

    // ── Open input YUV file ──────────────────────────────────────────────
    FILE* fin = fopen(cfg.inputFile.c_str(), "rb");
    if (!fin) throw std::runtime_error("x264: cannot open input: " + cfg.inputFile);
    FILE* fout = fopen(cfg.outputFile.c_str(), "wb");
    if (!fout) { fclose(fin); throw std::runtime_error("x264: cannot open output: " + cfg.outputFile); }

    // ── Configure x264 ──────────────────────────────────────────────────
    x264_param_t param;
    x264_param_default_preset(&param, "medium", nullptr);
    param.i_width       = cfg.width;
    param.i_height      = cfg.height;
    param.i_fps_num     = cfg.fps;
    param.i_fps_den     = 1;
    param.i_csp         = X264_CSP_I420;
    param.rc.i_rc_method = X264_RC_CQP;
    param.rc.i_qp_constant = cfg.qp;
    param.b_repeat_headers = 1;
    param.b_annexb         = 1;
    x264_param_apply_profile(&param, "high");

    x264_t* encoder = x264_encoder_open(&param);
    if (!encoder) { fclose(fin); fclose(fout); throw std::runtime_error("x264: encoder open failed"); }

    x264_picture_t pic, pic_out;
    x264_picture_alloc(&pic, X264_CSP_I420, cfg.width, cfg.height);

    int lumaSize   = cfg.width * cfg.height;
    int chromaSize = lumaSize / 4;
    int frameSize  = lumaSize + 2 * chromaSize;

    // ── Setup Async Ring Buffer ──────────────────────────────────────────
    const int POOL_SIZE = 4;
    std::queue<FrameBuffer> freeQueue;
    std::queue<FrameBuffer> readyQueue;
    std::mutex queueMutex;
    std::condition_variable cvReady;
    std::condition_variable cvFree;

    // Allocate standard CPU heap memory for the buffers
    for (int i = 0; i < POOL_SIZE; ++i) {
        FrameBuffer fb;
        fb.size = frameSize;
        fb.data = new uint8_t[frameSize];
        freeQueue.push(fb);
    }

    // ── Launch the Background Disk Reader Thread ─────────────────────────
    std::thread readerThread([&]() {
        while (true) {
            FrameBuffer fb;
            {
                std::unique_lock<std::mutex> lock(queueMutex);
                cvFree.wait(lock, [&]{ return !freeQueue.empty(); });
                fb = freeQueue.front();
                freeQueue.pop();
            }

            size_t bytesRead = fread(fb.data, 1, frameSize, fin);
            fb.isEOF = (bytesRead == 0);

            {
                std::lock_guard<std::mutex> lock(queueMutex);
                readyQueue.push(fb);
            }
            cvReady.notify_one();

            if (fb.isEOF) break;
        }
    });

    int framesEncoded = 0;
    auto t0 = std::chrono::high_resolution_clock::now();

    // ── Async Encode loop ────────────────────────────────────────────────
    while (cfg.frameCount == 0 || framesEncoded < cfg.frameCount) {
        FrameBuffer fb;

        // Instantly grab the next ready frame from RAM
        {
            std::unique_lock<std::mutex> lock(queueMutex);
            cvReady.wait(lock, [&]{ return !readyQueue.empty(); });
            fb = readyQueue.front();
            readyQueue.pop();
        }

        if (fb.isEOF) break;

        // Copy Y, U, V planes directly from our async buffer into x264
        memcpy(pic.img.plane[0], fb.data, lumaSize);
        memcpy(pic.img.plane[1], fb.data + lumaSize, chromaSize);
        memcpy(pic.img.plane[2], fb.data + lumaSize + chromaSize, chromaSize);

        pic.i_pts = framesEncoded;
        x264_nal_t* nals;
        int nalCount;
        int frameBytes = x264_encoder_encode(encoder, &nals, &nalCount, &pic, &pic_out);
        
        if (frameBytes > 0) {
            for (int i = 0; i < nalCount; ++i) {
                fwrite(nals[i].p_payload, 1, nals[i].i_payload, fout);
                result.outputBytes += nals[i].i_payload;
            }
        }

        // Recycle the buffer
        {
            std::lock_guard<std::mutex> lock(queueMutex);
            freeQueue.push(fb);
        }
        cvFree.notify_one();

        ++framesEncoded;
        if (frameBytes < 0) break;
    }

    // Wait for reader to finish
    readerThread.join();

    // ── Flush: drain all buffered frames ─────────────────────────────────
    {
        x264_nal_t* nals; int nalCount;
        while (x264_encoder_delayed_frames(encoder) > 0) {
            int frameBytes = x264_encoder_encode(encoder, &nals, &nalCount, nullptr, &pic_out);
            if (frameBytes > 0) {
                for (int i = 0; i < nalCount; ++i) {
                    fwrite(nals[i].p_payload, 1, nals[i].i_payload, fout);
                    result.outputBytes += nals[i].i_payload;
                }
            } else if (frameBytes < 0) {
                break;
            }
        }
    }

    auto t1 = std::chrono::high_resolution_clock::now();

    // ── Cleanup Buffer Pool ──────────────────────────────────────────────
    auto freeBufferPool = [&](std::queue<FrameBuffer>& q) {
        while (!q.empty()) {
            FrameBuffer fb = q.front();
            q.pop();
            delete[] fb.data;
        }
    };
    freeBufferPool(freeQueue);
    freeBufferPool(readyQueue);

    x264_picture_clean(&pic);
    x264_encoder_close(encoder);
    fclose(fin);
    fclose(fout);

    result.framesEncoded = framesEncoded;
    result.encodeTimeMs  = std::chrono::duration<double, std::milli>(t1 - t0).count();
    result.fps           = framesEncoded / (result.encodeTimeMs / 1000.0);
    return result;
}

EncodeResult encodeH265(const EncodeConfig& cfg) {
    EncodeResult result;
    result.encoderName = "CPU-x265";

    FILE* fin  = fopen(cfg.inputFile.c_str(),  "rb");
    if (!fin)  throw std::runtime_error("x265: cannot open input: " + cfg.inputFile);
    FILE* fout = fopen(cfg.outputFile.c_str(), "wb");
    if (!fout) { fclose(fin); throw std::runtime_error("x265: cannot open output: " + cfg.outputFile); }

    // ── Configure x265 ──────────────────────────────────────────────────
    x265_param* param = x265_param_alloc();
    x265_param_default_preset(param, "medium", nullptr);
    param->sourceWidth      = cfg.width;
    param->sourceHeight     = cfg.height;
    param->fpsNum           = cfg.fps;
    param->fpsDenom         = 1;
    param->internalCsp      = X265_CSP_I420;
    param->rc.rateControlMode = X265_RC_CQP;
    param->rc.qp            = cfg.qp;
    param->bRepeatHeaders   = 1;
    param->bAnnexB          = 1;
    // Suppress x265 console log during benchmark
    param->logLevel         = X265_LOG_NONE;

    x265_encoder* encoder = x265_encoder_open(param);
    if (!encoder) {
        x265_param_free(param);
        fclose(fin); fclose(fout);
        throw std::runtime_error("x265: encoder open failed");
    }

    x265_picture* pic = x265_picture_alloc();
    x265_picture_init(param, pic);
    pic->colorSpace = X265_CSP_I420;

    int lumaSize   = cfg.width * cfg.height;
    int chromaSize = lumaSize / 4;
    int frameSize  = lumaSize + 2 * chromaSize;

    pic->stride[0] = cfg.width;
    pic->stride[1] = cfg.width / 2;
    pic->stride[2] = cfg.width / 2;

    // ── Setup Async Ring Buffer ──────────────────────────────────────────
    const int POOL_SIZE = 4;
    std::queue<FrameBuffer> freeQueue;
    std::queue<FrameBuffer> readyQueue;
    std::mutex queueMutex;
    std::condition_variable cvReady;
    std::condition_variable cvFree;

    // Allocate standard CPU heap memory for the buffers
    for (int i = 0; i < POOL_SIZE; ++i) {
        FrameBuffer fb;
        fb.size = frameSize;
        fb.data = new uint8_t[frameSize];
        freeQueue.push(fb);
    }

    // ── Launch the Background Disk Reader Thread ─────────────────────────
    std::thread readerThread([&]() {
        while (true) {
            FrameBuffer fb;
            {
                std::unique_lock<std::mutex> lock(queueMutex);
                cvFree.wait(lock, [&]{ return !freeQueue.empty(); });
                fb = freeQueue.front();
                freeQueue.pop();
            }

            size_t bytesRead = fread(fb.data, 1, frameSize, fin);
            fb.isEOF = (bytesRead == 0);

            {
                std::lock_guard<std::mutex> lock(queueMutex);
                readyQueue.push(fb);
            }
            cvReady.notify_one();

            if (fb.isEOF) break;
        }
    });

    int framesEncoded = 0;
    auto t0 = std::chrono::high_resolution_clock::now();

    // ── Async Encode loop ────────────────────────────────────────────────
    while (cfg.frameCount == 0 || framesEncoded < cfg.frameCount) {
        FrameBuffer fb;

        // Instantly grab the next ready frame from RAM
        {
            std::unique_lock<std::mutex> lock(queueMutex);
            cvReady.wait(lock, [&]{ return !readyQueue.empty(); });
            fb = readyQueue.front();
            readyQueue.pop();
        }

        if (fb.isEOF) break;

        pic->pts = framesEncoded;

        // Map x265 planes directly to our async buffer
        pic->planes[0] = fb.data;
        pic->planes[1] = fb.data + lumaSize;
        pic->planes[2] = fb.data + lumaSize + chromaSize;

        x265_nal* nals;
        uint32_t     nalCount;
        x265_picture picOut;
        int ret = x265_encoder_encode(encoder, &nals, &nalCount, pic, &picOut);
        
        if (ret > 0) {
            for (uint32_t i = 0; i < nalCount; ++i) {
                fwrite(nals[i].payload, 1, nals[i].sizeBytes, fout);
                result.outputBytes += nals[i].sizeBytes;
            }
        }

        // Recycle the buffer
        {
            std::lock_guard<std::mutex> lock(queueMutex);
            freeQueue.push(fb);
        }
        cvFree.notify_one();

        ++framesEncoded;
        if (ret < 0) break;
    }

    // Wait for reader to finish
    readerThread.join();

    // ── Flush ────────────────────────────────────────────────────────────
    x265_nal* nals; uint32_t nalCount;
    x265_picture picOut;
    while (x265_encoder_encode(encoder, &nals, &nalCount, nullptr, &picOut) > 0) {
        for (uint32_t i = 0; i < nalCount; ++i) {
            fwrite(nals[i].payload, 1, nals[i].sizeBytes, fout);
            result.outputBytes += nals[i].sizeBytes;
        }
    }

    auto t1 = std::chrono::high_resolution_clock::now();

    // ── Cleanup Buffer Pool ──────────────────────────────────────────────
    auto freeBufferPool = [&](std::queue<FrameBuffer>& q) {
        while (!q.empty()) {
            FrameBuffer fb = q.front();
            q.pop();
            delete[] fb.data;
        }
    };
    freeBufferPool(freeQueue);
    freeBufferPool(readyQueue);

    x265_picture_free(pic);
    x265_encoder_close(encoder);
    x265_param_free(param);
    fclose(fin);
    fclose(fout);

    result.framesEncoded = framesEncoded;
    result.encodeTimeMs  = std::chrono::duration<double, std::milli>(t1 - t0).count();
    result.fps           = framesEncoded / (result.encodeTimeMs / 1000.0);
    return result;
}

} // namespace CpuEncoder
