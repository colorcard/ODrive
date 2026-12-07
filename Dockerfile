FROM ubuntu:24.04

# CMake-based firmware build environment.
RUN apt-get update && \
    DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        build-essential \
        ca-certificates \
        cmake \
        gcc-arm-none-eabi \
        git \
        ninja-build \
        python3 \
        python3-jinja2 \
        python3-jsonschema \
        python3-yaml && \
    rm -rf /var/lib/apt/lists/*

ENV BOARD_VERSION=v3.6-56V
ENV BUILD_TYPE=Release

WORKDIR /ODrive

# The repository is expected to be mounted at /ODrive.
CMD ["/bin/bash", "-lc", "cmake -S Firmware -B Firmware/build -G Ninja -DCONFIG_BOARD_VERSION=${BOARD_VERSION} -DCMAKE_BUILD_TYPE=${BUILD_TYPE} -DCONFIG_STRICT=ON && cmake --build Firmware/build --parallel"]
