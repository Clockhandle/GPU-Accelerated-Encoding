cmake_minimum_required(VERSION 3.18)
project(GPUAcceleratedEncoding CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ── Find system packages ───────────────────────────────────────────────────
find_package(PkgConfig REQUIRED)
find_package(Threads   REQUIRED)
find_package(CUDAToolkit REQUIRED)

pkg_check_modules(X264  REQUIRED x264)
pkg_check_modules(X265  REQUIRED x265)

# ── Header search paths ────────────────────────────────────────────────────
include_directories(
    ${CMAKE_SOURCE_DIR}/include                     # encoder.h
    /usr/local/include                              # ffnvcodec/ (nvEncodeAPI.h etc.)
    ${CUDAToolkit_INCLUDE_DIRS}                     # cuda.h
    ${X264_INCLUDE_DIRS}
    ${X265_INCLUDE_DIRS}
)

# ── Source files ───────────────────────────────────────────────────────────
set(SOURCES
    src/main.cpp
    src/cpu_encoder.cpp
    src/nvenc_encoder.cpp
)

add_executable(gpu_encode ${SOURCES})

# ── Link libraries ─────────────────────────────────────────────────────────
target_link_libraries(gpu_encode
    PRIVATE
        # CPU encoders
        ${X264_LIBRARIES}
        ${X265_LIBRARIES}

        # NVIDIA NVENC runtime (loaded dynamically by dynlink_loader)
        dl

        # NVML for GPU utilization monitoring
        nvidia-ml

        # CUDA context creation
        CUDA::cuda_driver

        # Threading (NVML poll thread)
        Threads::Threads
)

# Pass pkg-config link flags
target_link_options(gpu_encode PRIVATE
    ${X264_LDFLAGS}
    ${X265_LDFLAGS}
)

# ── Build type defaults ────────────────────────────────────────────────────
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

target_compile_options(gpu_encode PRIVATE
    -Wall -Wextra
    $<$<CONFIG:Release>:-O3>
    $<$<CONFIG:Debug>:-g -O0>
)

message(STATUS "Build type  : ${CMAKE_BUILD_TYPE}")
message(STATUS "CUDA include: ${CUDAToolkit_INCLUDE_DIRS}")
message(STATUS "x264 version: ${X264_VERSION}")
message(STATUS "x265 version: ${X265_VERSION}")
