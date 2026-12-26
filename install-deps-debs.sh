#!/usr/bin/env bash
set -euo pipefail

if [[ "$(uname -s)" != "Linux" ]] || ! command -v apt-get >/dev/null 2>&1; then
    echo "This script requires a Debian-based Linux system with apt-get." >&2
    exit 1
fi

if [[ "$EUID" -eq 0 ]]; then
    apt-get update
    apt-get install -y --no-install-recommends \
        build-essential \
        cmake \
        pkg-config \
        portaudio19-dev \
        libsndfile1-dev \
        libsamplerate0-dev \
        libcurl4-openssl-dev \
        libxml2-dev \
        libncurses-dev
else
    if ! command -v sudo >/dev/null 2>&1; then
        echo "Run this script as root or install sudo." >&2
        exit 1
    fi
    sudo apt-get update
    sudo apt-get install -y --no-install-recommends \
        build-essential \
        cmake \
        pkg-config \
        portaudio19-dev \
        libsndfile1-dev \
        libsamplerate0-dev \
        libcurl4-openssl-dev \
        libxml2-dev \
        libncurses-dev
fi
