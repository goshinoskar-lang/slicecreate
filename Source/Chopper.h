#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>

struct Slice
{
    juce::int64 start = 0, end = 0; // sample positions in the record
    juce::int64 length() const { return end - start; }
};

enum class ChopMode { Phrases = 0, Transients, Grid };

struct OnsetEnvelope
{
    std::vector<float> values; // spectral flux, one value per hop
    int hop = 512;
    double sampleRate = 44100.0;
};

// Analysis + auto-chopping. Everything here is offline (message/background thread).
namespace Chopper
{
OnsetEnvelope onsetEnvelope (const juce::AudioBuffer<float>& audio, double sampleRate);
double estimateTempo (const OnsetEnvelope& env);
juce::int64 findFirstBeat (const OnsetEnvelope& env, double bpm, double sampleRate);

struct Context
{
    juce::int64 totalLength = 0;
    double sampleRate = 44100.0;
    double bpm = 90.0;
    juce::int64 firstBeat = 0;
    const OnsetEnvelope* onsets = nullptr;

    double samplesPerBeat() const { return sampleRate * 60.0 / juce::jlimit (20.0, 400.0, bpm); }
};

// Phrases:    random bar-aligned loops of 1, 2 or 4 bars (crate-digging style)
// Transients: one-shots starting on the strongest hits
// Grid:       consecutive equal slices on the beat grid
std::vector<Slice> chop (const Context& ctx, ChopMode mode, int numSlices, juce::Random& rng);

// Human-readable length, e.g. "2 bars", "1 beat", "0.4 s"
juce::String describeLength (const Slice& s, const Context& ctx);
} // namespace Chopper
