#!/usr/bin/env bash
# Desktop Linux: configure + build + run the tests of the audio engine.
# Output goes to <repo>/build/linux (git-ignored). Extra arguments go to cmake configure.
# Prereqs: cmake >= 3.22, ninja, a C++17 compiler, alsa-lib headers, and (optional, JACK
# backend) jack2 headers -- NOT pipewire-jack. Vendored libusb/libFLAC: run once
#   git -C ../src_AudioEngine submodule update --init
# MP3 (optional): python3 scripts/initialize_files.py
set -euo pipefail
cd "$(dirname "$0")/../.."
cmake -S . -B build/linux -G Ninja "$@"
cmake --build build/linux
ctest --test-dir build/linux --output-on-failure
echo
echo "Engine libraries (ae_*.a) in build/linux/engine, tests and smoke tools in build/linux."
