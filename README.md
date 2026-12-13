# SliceCrate (prototype)

A crate-digging sampler instrument plugin (VST3 / AU / standalone) with a built-in crate of records you can
dig through, auto-chop, and play from MIDI pads.

## What it does
- **Built-in crate**: 6 original dusty soul/gospel/funk/jazz/lo-fi records (synthesised by
  `tools/make_demo_records.py`, so they're ours and free to ship), embedded in the plugin.
- **Your own crate**: every audio file (wav/aif/flac/ogg/mp3) under `~/Music/SliceCrate`
  (change with *Library folder...*), or drop a file onto the plugin / use *Open file...*.
- **DIG** pulls a random record (optionally filtered by genre); `<` `>` step through the crate.
- **Auto-chop** into 4–16 slices: *Phrases* (random 1/2/4-bar loops on the beat grid),
  *Transients* (one-shots on the strongest hits) or *Grid* (consecutive beats/bars).
  *Re-chop* rolls new slices. Tempo is read from the record or estimated.
- **Play**: MIDI notes C1–D#2 (36–51) trigger pads 1–16, or click the pads.
  Loop-while-held or one-shot, gate, choke, tape-style pitch ±12 st, optional sync to host tempo.
- **Edit**: drag a slice on the waveform to move it, drag its edges to resize (snaps to 1/4 beat;
  hold Shift for free), or use 1/2, 2x and beat nudges.
- **Drop MP3s (or wav/aif/flac) onto the plugin**: they're copied into your crate
  (`<crate>/Dropped`), loaded and auto-chopped. DIG finds them later.
- **Stems (Windows)**: SPLIT STEMS runs Demucs on the record and gives VOX / DRUMS / BASS /
  MUSIC mute + solo. Pads, playback and drag-out all follow the stem mix. Each song is split once
  and cached in `%APPDATA%\SliceCrate\Stems`. One-time setup: `setup-stems-windows.bat`.
- **Drag a pad into Ableton** to drop the slice as an audio clip (also saved to
  `~/Music/SliceCrate Exports`).
- Saves the record and your slices with the Ableton set.

## Build on a Mac
```
./build-mac.sh
```
Needs Xcode Command Line Tools and CMake. JUCE 8 is downloaded automatically.
The VST3 and AU get copied to `~/Library/Audio/Plug-Ins/`.

## Build on Windows
```
build-windows.bat          (VST3 + standalone; installs the VST3 to Common Files\VST3)
setup-stems-windows.bat    (one time, for SPLIT STEMS)
```
Needs Visual Studio 2022 Build Tools ("Desktop development with C++"), Git, and for stems
Python 3.10–3.12.

## Build anywhere else / tests
```
cmake -B build -DSLICECRATE_TESTS=ON && cmake --build build -j
./build/SliceCrateTests_artefacts/Release/SliceCrateTests
```

## Licensing notes
JUCE is dual-licensed (AGPLv3 or the JUCE commercial licence, which has a free tier for
small developers). If you plan to sell or distribute this, pick one of those.

The pixel font is Silkscreen by Jason Kottke (SIL Open Font License, see Resources/Fonts/OFL.txt).
