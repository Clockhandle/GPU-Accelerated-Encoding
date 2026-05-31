#include "encoder.h"

#include <iostream>
#include <iomanip>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <stdexcept>
#include <filesystem>

namespace fs = std::filesystem;

// ── Resolution presets ────────────────────────────────────────────────────
struct Resolution { int w, h; std::string label; };
static const Resolution RESOLUTIONS[] = {
    {1280,  720, "720p"},
    {1920, 1080, "1080p"},
    {3840, 2160, "4k"},
};

// ── Pretty print one result ───────────────────────────────────────────────
static void printResult(const EncodeResult& r, const std::string& res) {
    std::cout << std::fixed << std::setprecision(2)
              << "  [" << r.encoderName << " @ " << res << "]\n"
              << "    Frames  : " << r.framesEncoded << "\n"
              << "    Time    : " << r.encodeTimeMs << " ms\n"
              << "    FPS     : " << r.fps << "\n"
              << "    Size    : " << r.outputBytes / 1024.0 << " KB\n";
    if (r.gpuUtilPct >= 0)
        std::cout << "    GPU util: " << r.gpuUtilPct << " %\n";
}

// ── CSV helpers ───────────────────────────────────────────────────────────
static void writeCsvHeader(std::ofstream& f) {
    f << "encoder,resolution,width,height,frames,encode_time_ms,"
         "fps,output_kb,gpu_util_pct,psnr\n";
}

static void writeCsvRow(std::ofstream& f,
                        const EncodeResult& r,
                        const Resolution& res)
{
    f << r.encoderName << ","
      << res.label     << ","
      << res.w         << ","
      << res.h         << ","
      << r.framesEncoded << ","
      << std::fixed << std::setprecision(3)
      << r.encodeTimeMs  << ","
      << r.fps           << ","
      << r.outputBytes / 1024.0 << ","
      << (r.gpuUtilPct >= 0 ? r.gpuUtilPct : 0.0) << ","
      << (r.psnr >= 0 ? r.psnr : 0.0) << "\n";
}

// ── Run one encoder safely, return result or empty on failure ─────────────
template<typename Fn>
static EncodeResult runEncoder(const std::string& label, Fn fn) {
    std::cout << "  Running " << label << "... " << std::flush;
    try {
        EncodeResult r = fn();
        std::cout << "done (" << std::fixed << std::setprecision(1)
                  << r.fps << " fps)\n";
        return r;
    } catch (const std::exception& e) {
        std::cout << "FAILED: " << e.what() << "\n";
        EncodeResult empty;
        empty.encoderName = label;
        return empty;
    }
}

int main(int argc, char* argv[]) {
    // ── Parse args ────────────────────────────────────────────────────────
    std::string samplesDir = "../samples";
    int  frameCount = 300;
    int  fps        = 30;

    if (argc > 1) samplesDir  = argv[1];
    if (argc > 2) frameCount  = std::stoi(argv[2]);
    if (argc > 3) fps         = std::stoi(argv[3]);

    std::cout << "=== GPU-Accelerated Encoding Benchmark ===\n"
              << "Samples dir : " << samplesDir << "\n"
              << "Frames/run  : " << frameCount  << "\n"
              << "FPS         : " << fps          << "\n\n";

    // ── Prepare CSV output ────────────────────────────────────────────────
    fs::create_directories("../results");
    std::ofstream csv("../results/benchmark.csv");
    writeCsvHeader(csv);

    std::vector<EncodeResult> allResults;

    // ── Loop over resolutions ─────────────────────────────────────────────
    for (const auto& res : RESOLUTIONS) {
        std::string inputFile = samplesDir + "/sample_" + res.label + ".yuv";
        if (!fs::exists(inputFile)) {
            std::cout << "[SKIP] " << inputFile << " not found\n\n";
            continue;
        }

        std::cout << "── " << res.label << " (" << res.w << "x" << res.h << ") ──\n";

        EncodeConfig cfg;
        cfg.inputFile  = inputFile;
        cfg.width      = res.w;
        cfg.height     = res.h;
        cfg.frameCount = frameCount;
        cfg.fps        = fps;
        cfg.qp         = 23;

        // CPU x264
        cfg.outputFile = "../results/out_cpu_x264_" + res.label + ".h264";
        auto r1 = runEncoder("CPU-x264",  [&]{ return CpuEncoder::encodeH264(cfg); });
        if (r1.framesEncoded > 0) { writeCsvRow(csv, r1, res); allResults.push_back(r1); }

        // CPU x265
        cfg.outputFile = "../results/out_cpu_x265_" + res.label + ".h265";
        auto r2 = runEncoder("CPU-x265",  [&]{ return CpuEncoder::encodeH265(cfg); });
        if (r2.framesEncoded > 0) { writeCsvRow(csv, r2, res); allResults.push_back(r2); }

        // NVENC H264
        cfg.outputFile = "../results/out_nvenc_h264_" + res.label + ".h264";
        auto r3 = runEncoder("NVENC-H264", [&]{ return NvencEncoder::encodeH264(cfg); });
        if (r3.framesEncoded > 0) { writeCsvRow(csv, r3, res); allResults.push_back(r3); }

        // NVENC H265
        cfg.outputFile = "../results/out_nvenc_h265_" + res.label + ".h265";
        auto r4 = runEncoder("NVENC-H265", [&]{ return NvencEncoder::encodeH265(cfg); });
        if (r4.framesEncoded > 0) { writeCsvRow(csv, r4, res); allResults.push_back(r4); }

        std::cout << "\n";
    }

    // ── Print full summary ────────────────────────────────────────────────
    std::cout << "========== Full Results ==========\n";
    // Re-associate each result with its resolution label via encoderName suffix
    int resIdx = 0;
    for (int i = 0; i < (int)allResults.size(); ++i) {
        resIdx = (i / 4) % (int)(sizeof(RESOLUTIONS)/sizeof(RESOLUTIONS[0]));
        printResult(allResults[i], RESOLUTIONS[resIdx].label);
    }

    std::cout << "\nResults saved to: ../results/benchmark.csv\n";
    return 0;
}
