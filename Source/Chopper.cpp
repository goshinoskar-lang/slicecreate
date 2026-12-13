#include "Chopper.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>
#include <numeric>

namespace Chopper
{
OnsetEnvelope onsetEnvelope (const juce::AudioBuffer<float>& audio, double sampleRate)
{
    constexpr int order = 10, size = 1 << order, hop = 512;
    OnsetEnvelope env;
    env.hop = hop;
    env.sampleRate = sampleRate;

    const int len = audio.getNumSamples();
    if (len < size)
        return env;

    juce::dsp::FFT fft (order);
    juce::dsp::WindowingFunction<float> window (size, juce::dsp::WindowingFunction<float>::hann, false);
    std::vector<float> frame (size * 2), prev (size / 2 + 1, 0.0f);
    const int numFrames = (len - size) / hop + 1;
    env.values.resize ((size_t) numFrames, 0.0f);

    for (int f = 0; f < numFrames; ++f)
    {
        const int off = f * hop;
        std::fill (frame.begin(), frame.end(), 0.0f);
        for (int i = 0; i < size; ++i)
        {
            float v = 0.0f;
            for (int ch = 0; ch < audio.getNumChannels(); ++ch)
                v += audio.getSample (ch, off + i);
            frame[(size_t) i] = v;
        }
        window.multiplyWithWindowingTable (frame.data(), size);
        fft.performFrequencyOnlyForwardTransform (frame.data(), true);

        float flux = 0.0f;
        for (int b = 1; b <= size / 2; ++b)
        {
            auto mag = std::log1p (100.0f * frame[(size_t) b]);
            flux += juce::jmax (0.0f, mag - prev[(size_t) b]);
            prev[(size_t) b] = mag;
        }
        env.values[(size_t) f] = flux;
    }

    // Remove the slowly moving average so only "hits" remain, then normalise
    const int w = 8;
    std::vector<float> out (env.values.size());
    for (size_t i = 0; i < env.values.size(); ++i)
    {
        float sum = 0.0f;
        int n = 0;
        for (int k = -w; k <= w; ++k)
        {
            auto j = (int) i + k;
            if (j >= 0 && j < (int) env.values.size())
            {
                sum += env.values[(size_t) j];
                ++n;
            }
        }
        out[i] = juce::jmax (0.0f, env.values[i] - sum / (float) n);
    }
    auto mx = *std::max_element (out.begin(), out.end());
    if (mx > 0)
        for (auto& v : out)
            v /= mx;
    env.values = std::move (out);
    return env;
}

double estimateTempo (const OnsetEnvelope& env)
{
    const auto& o = env.values;
    if (o.size() < 64)
        return 90.0;

    const double framesPerSec = env.sampleRate / env.hop;
    double bestBpm = 90.0, bestScore = -1.0;

    // Scan tempos directly (fractional lags) with a prior that prefers ~100 BPM,
    // which keeps us out of double/half-time for most sample-able material.
    for (double bpm = 60.0; bpm <= 180.0; bpm += 0.25)
    {
        const double lag = framesPerSec * 60.0 / bpm;
        double score = 0.0;
        for (size_t i = 0; i < o.size(); ++i)
        {
            for (int mult = 1; mult <= 2; ++mult)
            {
                double jf = (double) i + lag * mult;
                auto j = (size_t) jf;
                if (j + 1 >= o.size())
                    break;
                auto frac = (float) (jf - (double) j);
                score += o[i] * (o[j] * (1.0f - frac) + o[j + 1] * frac) / mult;
            }
        }
        const double prior = std::exp (-0.5 * std::pow (std::log2 (bpm / 100.0) / 0.6, 2.0));
        score *= prior;
        if (score > bestScore)
        {
            bestScore = score;
            bestBpm = bpm;
        }
    }
    return std::round (bestBpm * 2.0) / 2.0;
}

juce::int64 findFirstBeat (const OnsetEnvelope& env, double bpm, double sampleRate)
{
    const auto& o = env.values;
    if (o.empty())
        return 0;
    const double framesPerBeat = (env.sampleRate / env.hop) * 60.0 / bpm;
    if (! std::isfinite (framesPerBeat) || framesPerBeat < 1.0)
        return 0;
    double bestPhase = 0.0, bestScore = -1.0;
    for (double phase = 0.0; phase < framesPerBeat; phase += 0.5)
    {
        double score = 0.0;
        for (double t = phase; t < (double) o.size(); t += framesPerBeat)
            score += o[(size_t) t];
        if (score > bestScore)
        {
            bestScore = score;
            bestPhase = phase;
        }
    }
    return (juce::int64) (bestPhase * env.hop * (sampleRate / env.sampleRate));
}

static std::vector<Slice> chopPhrases (const Context& ctx, int numSlices, juce::Random& rng)
{
    std::vector<Slice> out;
    const double bar = ctx.samplesPerBeat() * 4.0;
    const int numBars = (int) ((double) (ctx.totalLength - ctx.firstBeat) / bar);
    if (numBars < 1)
        return out;

    const int lengths[] = { 1, 1, 1, 2, 2, 2, 4, 4 };
    for (int i = 0; i < numSlices; ++i)
    {
        Slice best;
        // Try a few times to avoid picking the exact same region twice
        for (int attempt = 0; attempt < 8; ++attempt)
        {
            int bars = juce::jmin (numBars, lengths[rng.nextInt (8)]);
            int startBar = rng.nextInt (numBars - bars + 1);
            Slice s { ctx.firstBeat + (juce::int64) (startBar * bar), ctx.firstBeat + (juce::int64) ((startBar + bars) * bar) };
            best = s;
            // Prefer a start nobody else uses; later attempts only avoid exact duplicates
            bool dup = std::any_of (out.begin(), out.end(), [&] (const Slice& o)
                                    { return o.start == s.start && (attempt < 6 || o.end == s.end); });
            if (! dup)
                break;
        }
        best.end = juce::jmin (best.end, ctx.totalLength);
        out.push_back (best);
    }
    return out;
}

static std::vector<Slice> chopTransients (const Context& ctx, int numSlices, juce::Random& rng)
{
    std::vector<Slice> out;
    if (ctx.onsets == nullptr || ctx.onsets->values.empty())
        return out;

    const auto& o = ctx.onsets->values;
    const double samplesPerFrame = ctx.onsets->hop * (ctx.sampleRate / ctx.onsets->sampleRate);

    // Local peaks above the mean
    const float mean = std::accumulate (o.begin(), o.end(), 0.0f) / (float) o.size();
    std::vector<std::pair<float, int>> peaks;
    for (int i = 2; i < (int) o.size() - 2; ++i)
        if (o[(size_t) i] > mean * 1.5f && o[(size_t) i] >= o[(size_t) i - 1] && o[(size_t) i] > o[(size_t) i + 1]
            && o[(size_t) i] >= o[(size_t) i - 2] && o[(size_t) i] > o[(size_t) i + 2])
            peaks.push_back ({ o[(size_t) i] * (0.85f + 0.3f * rng.nextFloat()), i }); // a bit of randomness for re-chops

    std::sort (peaks.begin(), peaks.end(), [] (auto& a, auto& b) { return a.first > b.first; });

    const auto minGap = (juce::int64) (0.12 * ctx.sampleRate);
    std::vector<juce::int64> starts;
    for (auto& p : peaks)
    {
        // Back up a few ms so the attack isn't clipped
        auto pos = juce::jmax ((juce::int64) 0, (juce::int64) (p.second * samplesPerFrame) - (juce::int64) (0.005 * ctx.sampleRate));
        bool tooClose = std::any_of (starts.begin(), starts.end(), [&] (auto s) { return std::abs (s - pos) < minGap; });
        if (! tooClose)
            starts.push_back (pos);
        if ((int) starts.size() >= numSlices)
            break;
    }
    std::sort (starts.begin(), starts.end());

    const auto maxLen = (juce::int64) (ctx.samplesPerBeat() * 2.0);
    for (size_t i = 0; i < starts.size(); ++i)
    {
        auto next = i + 1 < starts.size() ? starts[i + 1] : ctx.totalLength;
        out.push_back ({ starts[i], juce::jmin (next, starts[i] + maxLen, ctx.totalLength) });
    }
    return out;
}

static std::vector<Slice> chopGrid (const Context& ctx, int numSlices, juce::Random& rng)
{
    std::vector<Slice> out;
    const double beat = ctx.samplesPerBeat();
    const int numBeats = (int) ((double) (ctx.totalLength - ctx.firstBeat) / beat);
    if (numBeats < 1)
        return out;

    // Biggest power-of-two beat length (max 1 bar) that lets all slices fit
    int beatsPer = 4;
    while (beatsPer > 1 && beatsPer * numSlices > numBeats)
        beatsPer /= 2;
    const int needed = juce::jmin (numBeats, beatsPer * numSlices);
    const int maxStartBar = juce::jmax (0, (numBeats - needed) / 4);
    const int startBeat = rng.nextInt (maxStartBar + 1) * 4;

    for (int i = 0; i < numSlices; ++i)
    {
        auto b0 = startBeat + i * beatsPer;
        if (b0 + beatsPer > numBeats)
            break;
        out.push_back ({ ctx.firstBeat + (juce::int64) (b0 * beat), ctx.firstBeat + (juce::int64) ((b0 + beatsPer) * beat) });
    }
    return out;
}

std::vector<Slice> chop (const Context& ctx, ChopMode mode, int numSlices, juce::Random& rng)
{
    switch (mode)
    {
        case ChopMode::Phrases:    return chopPhrases (ctx, numSlices, rng);
        case ChopMode::Transients: return chopTransients (ctx, numSlices, rng);
        case ChopMode::Grid:       return chopGrid (ctx, numSlices, rng);
    }
    return {};
}

juce::String describeLength (const Slice& s, const Context& ctx)
{
    const double beats = (double) s.length() / ctx.samplesPerBeat();
    const double rounded = std::round (beats * 4.0) / 4.0;
    if (std::abs (beats - rounded) < 0.02 && rounded >= 0.25)
    {
        if (std::fmod (rounded, 4.0) == 0.0)
        {
            auto bars = (int) (rounded / 4.0);
            return juce::String (bars) + (bars == 1 ? " bar" : " bars");
        }
        if (rounded == 1.0)
            return "1 beat";
        return juce::String (rounded, rounded == std::floor (rounded) ? 0 : 2) + " beats";
    }
    return juce::String ((double) s.length() / ctx.sampleRate, 2) + " s";
}
} // namespace Chopper
