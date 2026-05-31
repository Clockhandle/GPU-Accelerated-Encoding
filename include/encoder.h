#pragma once

#include <string>
#include <cstdint>

// ─────────────────────────────────────────────
//  Shared configuration passed to all encoders
// ─────────────────────────────────────────────
struct EncodeConfig {
    std::string inputFile;   // Path to raw YUV420p file
    std::string outputFile;  // Path to write encoded bitstream
    int width       = 1920;
    int height      = 1080;
    int frameCount  = 0;     // 0 = encode until EOF
    int fps         = 30;
    int bitrate     = 4000000; // bps
    int qp          = 23;      // quality parameter (used by x264/x265)
};

// ─────────────────────────────────────────────
//  Results populated by each encoder after run
// ─────────────────────────────────────────────
struct EncodeResult {
    std::string encoderName;
    double      encodeTimeMs   = 0.0;  // wall-clock encode duration
    double      fps            = 0.0;  // frames / encodeTimeSec
    int         framesEncoded  = 0;
    uint64_t    outputBytes    = 0;    // compressed output size
    double      gpuUtilPct     = -1.0; // -1 if not applicable
    double      psnr           = -1.0; // optional, -1 if not measured
};

// ─────────────────────────────────────────────
//  Encoder interfaces
// ─────────────────────────────────────────────
namespace CpuEncoder {
    // Encode using libx264
    EncodeResult encodeH264(const EncodeConfig& cfg);
    // Encode using libx265
    EncodeResult encodeH265(const EncodeConfig& cfg);
}

namespace NvencEncoder {
    // Encode using NVENC H.264 (hardware)
    EncodeResult encodeH264(const EncodeConfig& cfg);
    // Encode using NVENC HEVC (hardware)
    EncodeResult encodeH265(const EncodeConfig& cfg);
}
