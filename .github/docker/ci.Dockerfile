# Linux CI image for Freya: GCC 16.2, SDL3 build dependencies and Vulkan.
# Published by .github/workflows/ci-image.yml.
FROM ubuntu:26.10

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        gcc-16=16.2.0-3ubuntu1 g++-16=16.2.0-3ubuntu1 \
        ca-certificates curl git make cmake ninja-build ccache pkg-config zstd \
        libvulkan-dev \
        libx11-dev libxext-dev libxrandr-dev libxcursor-dev \
        libxi-dev libxinerama-dev libxxf86vm-dev libxss-dev \
        libxkbcommon-dev libxkbcommon-x11-dev \
        libwayland-dev wayland-protocols \
        libdrm-dev libgbm-dev libegl-dev libgl-dev \
        libudev-dev libdbus-1-dev \
        libpulse-dev libasound2-dev \
        python3 \
    && rm -rf /var/lib/apt/lists/* \
    && update-alternatives --install /usr/bin/gcc gcc /usr/bin/gcc-16 100 \
        --slave /usr/bin/g++ g++ /usr/bin/g++-16 \
        --slave /usr/bin/gcov gcov /usr/bin/gcov-16 \
    && update-alternatives --install /usr/bin/cc cc /usr/bin/gcc-16 100 \
    && update-alternatives --install /usr/bin/c++ c++ /usr/bin/g++-16 100 \
    && test "$(g++ -dumpfullversion | cut -d. -f1-2)" = "16.2"
