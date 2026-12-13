#!/bin/bash
# Builds SliceCrate as VST3 + AU (+ a standalone app) and installs the plugins
# into ~/Library/Audio/Plug-Ins so Ableton can find them.
# Needs: Xcode Command Line Tools (xcode-select --install) and CMake (brew install cmake).
set -e
cd "$(dirname "$0")"
if ! command -v cmake >/dev/null; then
  echo "CMake is missing. Install it with: brew install cmake   (or download from cmake.org)"; exit 1
fi
if ! xcode-select -p >/dev/null 2>&1; then
  echo "Xcode Command Line Tools are missing. Run: xcode-select --install"; exit 1
fi
cmake -B build -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release -j"$(sysctl -n hw.ncpu)"
echo
echo "Done. Installed:"
ls -d ~/Library/Audio/Plug-Ins/VST3/SliceCrate.vst3 ~/Library/Audio/Plug-Ins/Components/SliceCrate.component 2>/dev/null
echo "In Ableton: Settings > Plug-Ins > turn on 'Use VST3 Plug-In User Folder' and/or 'Use Audio Units v2', then Rescan."
