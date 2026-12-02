#!/usr/bin/env bash
set -euo pipefail

if [[ ${EUID} -ne 0 ]]; then
    echo "Run with sudo: sudo bash $0" >&2
    exit 1
fi

# System headers and desktop utilities only; current CMake, .NET and a C++20
# toolchain are installed separately in the user's build environment.
apt-get update
apt-get install -y \
    build-essential pkg-config python3 ninja-build curl git zip unzip \
    autoconf automake libtool bison flex \
    libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libxext-dev \
    libgl1-mesa-dev libwayland-dev libxkbcommon-dev \
    libssl-dev libvulkan-dev vulkan-tools glslang-tools kdialog zenity xclip xdotool
