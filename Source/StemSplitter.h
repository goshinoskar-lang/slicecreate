#pragma once

#include "Library.h"

// Splits a record into 4 stems (vox, drums, bass, music) with Demucs, running as an
// external Python process. Results are cached per record, so each song is split once.
//
// Setup (Windows): run setup-stems-windows.bat once. It creates a private Python venv at
// %APPDATA%\SliceCrate\demucs-venv with Demucs installed, which is where we look for it.
namespace StemSplitter
{
enum Stem { vox = 0, drums, bass, music, numStems };
const char* stemName (int s);

// Compiled in on Windows only (see SLICECRATE_ENABLE_STEMS in CMakeLists.txt)
bool isEnabled();
// Demucs environment found on this machine?
bool isInstalled();
juce::File getVenvFolder();
juce::File getPythonExe();
juce::File getCacheFolderFor (const Record& r);

// Loads previously split stems into `s` (resampled/fitted to its audio). Returns true if found.
bool loadCached (SampleData& s, juce::AudioFormatManager& fm);

struct Progress
{
    std::function<void (float, const juce::String&)> update; // 0..1, status text
    std::function<bool()> shouldCancel;
};

// Runs Demucs on `s` and fills its stems (blocking; call from a background thread).
// Returns an empty string on success, otherwise an error to show the user.
juce::String split (SampleData& s, juce::AudioFormatManager& fm, const Progress& progress);
} // namespace StemSplitter
