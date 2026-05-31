#include "encoder.h"

#include <x264.h>
#include <x265.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace CpuEncoder {

EncodeResult encodeH264(const EncodeConfig& cfg) {
    EncodeResult result;
    result.encoderName = "CPU-x264";

    // ── Open input YUV file ──────────────────────────────────────────────
    FILE* fin = fopen(cfg.inputFile.c_str(), "rb");
    if (!fin)
        throw std::runtime_error("x264: cannot open input: " + cfg.inputFile);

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

    // ── Alloc picture ───────────────────────────────────────────────────
    x264_picture_t pic, pic_out;
    x264_picture_alloc(&pic, X264_CSP_I420, cfg.width, cfg.height);

    int lumaSize   = cfg.width * cfg.height;
    int chromaSize = lumaSize / 4;
    int frameSize  = lumaSize + 2 * chromaSize;
    std::vector<uint8_t> yuvBuf(frameSize);
    int framesEncoded = 0;

    auto t0 = std::chrono::high_resolution_clock::now();

    // ── Encode loop ──────────────────────────────────────────────────────
    while (cfg.frameCount == 0 || framesEncoded < cfg.frameCount) {
        size_t bytesRead = fread(yuvBuf.data(), 1, frameSize, fin);
        if (bytesRead == 0) break;
        // Copy Y, U, V planes into x264's allocated picture buffers
        memcpy(pic.img.plane[0], yuvBuf.data(),                    lumaSize);
        memcpy(pic.img.plane[1], yuvBuf.data() + lumaSize,         chromaSize);
        memcpy(pic.img.plane[2], yuvBuf.data() + lumaSize + chromaSize, chromaSize);

        pic.i_pts = framesEncoded;
        x264_nal_t* nals;
        int nalCount;
        int frameBytes = x264_encoder_encode(encoder, &nals, &nalCount, &pic, &pic_out);
        if (frameBytes < 0) break;
        if (frameBytes > 0) {
            for (int i = 0; i < nalCount; ++i) {
                fwrite(nals[i].p_payload, 1, nals[i].i_payload, fout);
                result.outputBytes += nals[i].i_payload;
            }
        }
        ++framesEncoded;
    }

    // ── Flush: drain all buffered frames ─────────────────────────────────
    // x264 lookahead can buffer ALL submitted frames; must use
    // x264_encoder_delayed_frames() to know when draining is complete,
    // because encode() can return 0 bytes even with frames still queued.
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
                break; // encode error
            }
        }
    }

    auto t1 = std::chrono::high_resolution_clock::now();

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
    std::vector<uint8_t> yuvBuf(lumaSize + 2 * chromaSize);
    pic->planes[0] = yuvBuf.data();
    pic->planes[1] = yuvBuf.data() + lumaSize;
    pic->planes[2] = yuvBuf.data() + lumaSize + chromaSize;
    pic->stride[0] = cfg.width;
    pic->stride[1] = cfg.width / 2;
    pic->stride[2] = cfg.width / 2;

    int framesEncoded = 0;
    auto t0 = std::chrono::high_resolution_clock::now();

    // ── Encode loop ──────────────────────────────────────────────────────
    while (cfg.frameCount == 0 || framesEncoded < cfg.frameCount) {
        if (fread(yuvBuf.data(), 1, yuvBuf.size(), fin) == 0) break;
        pic->pts = framesEncoded;

        x265_nal*    nals;
        uint32_t     nalCount;
        x265_picture picOut;
        int ret = x265_encoder_encode(encoder, &nals, &nalCount, pic, &picOut);
        if (ret < 0) break;
        if (ret > 0) {
            for (uint32_t i = 0; i < nalCount; ++i) {
                fwrite(nals[i].payload, 1, nals[i].sizeBytes, fout);
                result.outputBytes += nals[i].sizeBytes;
            }
        }
        ++framesEncoded;
    }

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
