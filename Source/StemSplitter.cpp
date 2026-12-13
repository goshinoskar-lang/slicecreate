#include "StemSplitter.h"

namespace StemSplitter
{
// Demucs' own file names, in our Stem order
static const char* demucsNames[] = { "vocals", "drums", "bass", "other" };

const char* stemName (int s)
{
    static const char* names[] = { "VOX", "DRUMS", "BASS", "MUSIC" };
    return names[juce::jlimit (0, numStems - 1, s)];
}

bool isEnabled()
{
#if SLICECRATE_ENABLE_STEMS
    return true;
#else
    return false;
#endif
}

juce::File getVenvFolder()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("SliceCrate")
        .getChildFile ("demucs-venv");
}

juce::File getPythonExe()
{
#if JUCE_WINDOWS
    return getVenvFolder().getChildFile ("Scripts").getChildFile ("python.exe");
#else
    return getVenvFolder().getChildFile ("bin").getChildFile ("python");
#endif
}

bool isInstalled()
{
    return getPythonExe().existsAsFile();
}

juce::File getCacheFolderFor (const Record& r)
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("SliceCrate")
        .getChildFile ("Stems")
        .getChildFile (juce::String::toHexString (r.id.hashCode64()));
}

static juce::File stemFile (const juce::File& cache, int stem)
{
    return cache.getChildFile ("htdemucs").getChildFile ("input").getChildFile (juce::String (demucsNames[stem]) + ".wav");
}

// Read a stem and make it line up sample-for-sample with the record
static bool readStem (const juce::File& f, const SampleData& s, juce::AudioBuffer<float>& out, juce::AudioFormatManager& fm)
{
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (f));
    if (reader == nullptr)
        return false;

    juce::AudioBuffer<float> raw (2, (int) reader->lengthInSamples);
    reader->read (&raw, 0, raw.getNumSamples(), 0, true, true);
    if (reader->numChannels == 1)
        raw.copyFrom (1, 0, raw, 0, 0, raw.getNumSamples());

    const int target = s.audio.getNumSamples();
    out.setSize (2, target);
    out.clear();
    if (std::abs (reader->sampleRate - s.sampleRate) < 1.0)
    {
        for (int ch = 0; ch < 2; ++ch)
            out.copyFrom (ch, 0, raw, ch, 0, juce::jmin (target, raw.getNumSamples()));
    }
    else
    {
        const double ratio = reader->sampleRate / s.sampleRate;
        for (int ch = 0; ch < 2; ++ch)
        {
            juce::LagrangeInterpolator interp;
            const int avail = (int) ((double) raw.getNumSamples() / ratio) - 4;
            interp.process (ratio, raw.getReadPointer (ch), out.getWritePointer (ch), juce::jmin (target, juce::jmax (0, avail)));
        }
    }
    return true;
}

bool loadCached (SampleData& s, juce::AudioFormatManager& fm)
{
    auto cache = getCacheFolderFor (s.record);
    for (int i = 0; i < numStems; ++i)
        if (! stemFile (cache, i).existsAsFile())
            return false;

    std::vector<juce::AudioBuffer<float>> stems ((size_t) numStems);
    for (int i = 0; i < numStems; ++i)
        if (! readStem (stemFile (cache, i), s, stems[(size_t) i], fm))
            return false;
    s.stems = std::move (stems);
    return true;
}

juce::String split (SampleData& s, juce::AudioFormatManager& fm, const Progress& progress)
{
    if (! isInstalled())
        return "Stem splitter not installed. Run setup-stems-windows.bat once, then try again.";

    auto cache = getCacheFolderFor (s.record);
    cache.createDirectory();

    // 1. Write the record out as a WAV for Demucs
    progress.update (0.02f, "PREPARING");
    auto input = cache.getChildFile ("input.wav");
    {
        input.deleteFile();
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> os (input.createOutputStream().release());
        if (os == nullptr)
            return "Couldn't write to " + cache.getFullPathName();
        auto writer = wav.createWriterFor (os, juce::AudioFormatWriterOptions()
                                                   .withSampleRate (s.sampleRate)
                                                   .withNumChannels (2)
                                                   .withBitsPerSample (16));
        if (writer == nullptr)
            return "Couldn't create a WAV for Demucs";
        writer->writeFromAudioSampleBuffer (s.audio, 0, s.audio.getNumSamples());
    }

    // 2. Run Demucs (4-stem htdemucs model). The first run downloads the model (~80 MB).
    juce::ChildProcess proc;
    juce::StringArray args { getPythonExe().getFullPathName(), "-m", "demucs", "-n", "htdemucs",
                             "-o", cache.getFullPathName(), input.getFullPathName() };
    if (! proc.start (args, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr))
        return "Couldn't start Python at " + getPythonExe().getFullPathName();

    progress.update (0.05f, "SPLITTING");
    juce::String log;
    char buf[1024];
    for (;;)
    {
        if (progress.shouldCancel())
        {
            proc.kill();
            return "Cancelled";
        }
        const int n = proc.readProcessOutput (buf, sizeof (buf));
        if (n <= 0)
            break;
        log += juce::String::fromUTF8 (buf, n);
        if (log.length() > 20000)
            log = log.getLastCharacters (10000);

        // Demucs shows a tqdm bar like " 45%|####      |". Grab the latest percentage.
        auto pct = log.upToLastOccurrenceOf ("%|", false, false).getLastCharacters (3).trim();
        if (pct.containsOnly ("0123456789") && pct.isNotEmpty())
            progress.update (0.05f + 0.9f * (float) pct.getIntValue() / 100.0f, "SPLITTING " + pct + "%");
    }
    proc.waitForProcessToFinish (5000);
    input.deleteFile();

    if (proc.getExitCode() != 0)
        return "Demucs failed:\n" + log.getLastCharacters (600);

    // 3. Load the stems
    progress.update (0.97f, "LOADING STEMS");
    if (! loadCached (s, fm))
        return "Demucs finished but the stem files weren't found in " + cache.getFullPathName();
    return {};
}
} // namespace StemSplitter
