# GPU-Accelerated Encoding Benchmark

Benchmarks H.264 and H.265 encoding across four encoder backends at 720p, 1080p, and 4K:

| Encoder | Backend | Type |
|---|---|---|
| **CPU-x264** | libx264 | Software H.264 |
| **CPU-x265** | libx265 | Software H.265 |
| **NVENC-H264** | NVIDIA NVENC (direct API) | Hardware H.264 |
| **NVENC-H265** | NVIDIA NVENC (direct API) | Hardware H.265 |

Metrics measured: encoding FPS, encode time (ms), output file size, GPU utilization %, and PSNR (dB).

---

## Requirements

### Hardware
- NVIDIA GPU with NVENC support (Maxwell/GTX 900 series or newer)

### System packages
```bash
# NVIDIA driver + NVML
sudo apt install nvidia-driver-XXX libnvidia-ml-dev

# Build tools
sudo apt install build-essential cmake pkg-config

# CPU encoders
sudo apt install libx264-dev libx265-dev

# CUDA Toolkit (for context creation)
sudo apt install nvidia-cuda-toolkit

# NVENC headers (nv-codec-headers)
git clone https://github.com/FFmpeg/nv-codec-headers.git
cd nv-codec-headers && sudo make install

# ffmpeg (for PSNR measurement and sample generation)
sudo apt install ffmpeg

# Python 3 (for visualization)
sudo apt install python3 python3-venv
```

---

## Build

```bash
# From the repo root
mkdir -p build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
cmake --build . -j$(nproc)
```

The compiled binary will be at `build/gpu_encode`.

---

## Generate Test Samples

Raw YUV420p test samples are required but not included in the repo (too large).  
Generate them with ffmpeg:

```bash
mkdir -p samples

ffmpeg -f lavfi -i testsrc2=size=1280x720:rate=30   -t 10 -pix_fmt yuv420p samples/sample_720p.yuv
ffmpeg -f lavfi -i testsrc2=size=1920x1080:rate=30  -t 10 -pix_fmt yuv420p samples/sample_1080p.yuv
ffmpeg -f lavfi -i testsrc2=size=3840x2160:rate=30  -t 10 -pix_fmt yuv420p samples/sample_4k.yuv
```

Each command generates 300 frames (10 seconds at 30 fps).

---

## Run the Benchmark

```bash
cd build
./gpu_encode [samplesDir] [frameCount] [fps]
```

| Argument | Default | Description |
|---|---|---|
| `samplesDir` | `../samples` | Directory containing the `.yuv` files |
| `frameCount` | `300` | Number of frames to encode per run |
| `fps` | `30` | Frame rate used for timing calculations |

**Examples:**

```bash
# Full 300-frame benchmark (default)
./gpu_encode ../samples 300 30

# Quick 30-frame smoke test
./gpu_encode ../samples 30 30
```

Results are written to `results/benchmark.csv` and encoded output files to `results/`.

---

## Visualize Results

```bash
# From the repo root — set up Python venv once
python3 -m venv .venv
.venv/bin/pip install pandas matplotlib

# Generate charts
.venv/bin/python scripts/visualize.py
```

Charts are saved to `results/charts/`:

| File | Description |
|---|---|
| `01_fps_comparison.png` | Encoding speed (FPS) across all encoders and resolutions |
| `02_encode_time.png` | Encode time in ms (log scale) |
| `03_output_size.png` | Output file size in MB |
| `04_gpu_utilization.png` | NVENC GPU utilization % |
| `05_nvenc_speedup.png` | NVENC speedup ratio over CPU counterpart |
| `06_psnr_comparison.png` | Average PSNR (dB) quality comparison |
| `07_dashboard.png` | FPS summary dashboard across all resolutions |

---

## Project Structure

```
.
├── CMakeLists.txt
├── include/
│   └── encoder.h           # Shared structs: EncodeConfig, EncodeResult
├── src/
│   ├── main.cpp            # Benchmark runner, CSV output, PSNR measurement
│   ├── cpu_encoder.cpp     # x264 and x265 encoding pipelines
│   └── nvenc_encoder.cpp   # NVENC direct API pipeline (H.264 + H.265)
├── sdk/nvenc/              # NVENC/CUDA dynlink headers (from nv-codec-headers)
├── scripts/
│   └── visualize.py        # Matplotlib chart generation
├── samples/                # Raw YUV test files (not tracked, generate locally)
├── results/
│   ├── benchmark.csv       # Latest benchmark results
│   └── charts/             # Generated PNG charts
└── build/
    └── gpu_encode          # Compiled benchmark binary
```

---

## Sample Results (RTX 3060, 300 frames)

| Encoder | 720p FPS | 1080p FPS | 4K FPS | Avg PSNR |
|---|---|---|---|---|
| CPU-x264 | 541 | 385 | 117 | ~23 dB |
| CPU-x265 | 122 | 71 | 33 | ~23 dB |
| NVENC-H264 | **970** | **455** | 118 | ~23 dB |
| NVENC-H265 | **875** | **406** | 106 | ~23 dB |

> All encoders run at QP=23. PSNR values are nearly identical across encoders at the same QP, confirming the benchmark measures speed, not quality tradeoffs.
