// Headless checks: every built-in record loads, chops in every mode,
// tempo estimation is close, and MIDI notes actually produce audio.
#include "../Source/PluginProcessor.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (! (cond)) { ++failures; std::cout << "FAIL: " << msg << "\n"; } else std::cout << "ok:   " << msg << "\n"; } while (0)

static void pump (SliceCrateProcessor& p)
{
    for (int i = 0; i < 400 && (p.isLoading() || p.getSample() == nullptr); ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
    juce::MessageManager::getInstance()->runDispatchLoopUntil (20);
}

static float render (SliceCrateProcessor& p, int note, int blocks)
{
    juce::AudioBuffer<float> buf (2, 512);
    juce::MidiBuffer midi;
    float peak = 0.0f;
    for (int b = 0; b < blocks; ++b)
    {
        midi.clear();
        if (b == 0) midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 10);
        if (b == blocks - 1) midi.addEvent (juce::MidiMessage::noteOff (1, note), 0);
        p.processBlock (buf, midi);
        peak = juce::jmax (peak, buf.getMagnitude (0, 512));
    }
    return peak;
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();

    SliceCrateProcessor p;
    p.prepareToPlay (48000.0, 512);
    auto& recs = p.getLibrary().getRecords();
    int builtIns = 0;
    for (auto& r : recs) builtIns += r.builtIn ? 1 : 0;
    CHECK (builtIns == 12, "12 built-in records + breaks found (got " << builtIns << ")");

    for (int i = 0; i < recs.size(); ++i)
    {
        if (! recs[i].builtIn) continue;
        auto r = recs[i];
        p.loadRecord (i);
        pump (p);
        auto s = p.getSample();
        CHECK (s != nullptr && s->audio.getNumSamples() > 44100 * (r.drums ? 5 : 10), r.title << " loads (" << (s ? s->audio.getNumSamples() / s->sampleRate : 0) << " s)");
        if (s == nullptr) continue;

        // Tempo estimate as if we didn't know it
        auto est = Chopper::estimateTempo (s->onsets);
        if (! r.drums) // breaks carry their tempo; half-time ones fool the estimator by design
        CHECK (std::abs (est - r.bpm) < 2.0, r.title << ": estimated " << est << " BPM vs real " << r.bpm);

        for (int m = 0; m < 3; ++m)
        {
            p.setChopMode ((ChopMode) m);
            p.setNumSlices (8);
            int n = p.getNumActivePads();
            bool valid = n > 0;
            for (int k = 0; k < n; ++k)
            {
                auto sl = p.getPad (k);
                valid = valid && sl.start >= 0 && sl.end <= s->audio.getNumSamples() && sl.length() > 0;
            }
            CHECK (valid && n >= 4, r.title << ": chop mode " << m << " -> " << n << " valid slices");
        }
        float peak = render (p, SliceCrateProcessor::baseNote, 40);
        CHECK (peak > 0.05f && peak < 2.0f, r.title << ": pad 1 plays (peak " << peak << ")");
    }

    // Drums deck + LINK
    {
        p.setEditDeck (SliceCrateProcessor::drumDeck);
        pump (p);
        CHECK (p.getSample() != nullptr && p.getSample()->record.drums, "drums deck starts with a break: " << (p.getSample() ? p.getSample()->record.title : juce::String()));
        float drumPeak = render (p, SliceCrateProcessor::baseNoteFor (SliceCrateProcessor::drumDeck), 40);
        CHECK (drumPeak > 0.05f, "drum pad 1 (E2) plays (peak " << drumPeak << ")");
        p.setLinkPad (0);
        p.setEditDeck (SliceCrateProcessor::sampleDeck);

        // Sample pad alone vs with LINK: drums add energy
        juce::AudioBuffer<float> buf (2, 512);
        auto energy = [&] (bool link)
        {
            p.params.getParameter ("link")->setValueNotifyingHost (link ? 1.0f : 0.0f);
            juce::MidiBuffer midi;
            double e = 0;
            for (int b = 0; b < 60; ++b)
            {
                midi.clear();
                if (b == 0) midi.addEvent (juce::MidiMessage::noteOn (1, SliceCrateProcessor::baseNote, (juce::uint8) 100), 0);
                if (b == 59) midi.addEvent (juce::MidiMessage::noteOff (1, SliceCrateProcessor::baseNote), 0);
                p.processBlock (buf, midi);
                for (int i = 0; i < 512; ++i) e += buf.getSample (0, i) * buf.getSample (0, i);
            }
            return e;
        };
        double plain = energy (false), linked = energy (true);
        CHECK (linked > plain * 1.1, "LINK mixes drums under the sample pad (energy " << plain << " -> " << linked << ")");
        auto lf = p.exportPad (0);
        CHECK (lf.getFileName().contains ("+ drums") && lf.existsAsFile(), "export with LINK bounces sample + drums: " << lf.getFileName());
        p.params.getParameter ("link")->setValueNotifyingHost (0.0f);
    }

    // Export a slice and read it back
    auto f = p.exportPad (0);
    std::unique_ptr<juce::AudioFormatReader> rd (fm.createReaderFor (f));
    CHECK (rd != nullptr && rd->lengthInSamples == p.getPad (0).length(), "pad export writes a WAV of the right length: " << f.getFullPathName());

    // State round-trip keeps record + slices
    juce::MemoryBlock state;
    p.getStateInformation (state);
    auto before = p.getPad (2);
    auto id = p.getSample()->record.id;
    SliceCrateProcessor q;
    q.setStateInformation (state.getData(), (int) state.getSize());
    for (int i = 0; i < 50; ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil (20);
    CHECK (q.getSample() != nullptr && q.getSample()->record.id == id && q.getPad (2).start == before.start && q.getPad (2).end == before.end,
           "saved session restores the same record and slices");

    // Drop a file from outside the crate: it gets copied in and loaded
    {
        auto outside = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Dropped Test Song.wav");
        f.copyFileTo (outside);
        p.loadFile (outside);
        pump (p);
        auto copied = p.getLibrary().getUserFolder().getChildFile ("Dropped").getChildFile (outside.getFileName());
        CHECK (copied.existsAsFile() && p.getLibrary().indexOf (copied.getFullPathName()) >= 0, "dropped song is copied into the crate");
        CHECK (p.getSample() != nullptr && p.getSample()->record.id == copied.getFullPathName() && p.getNumActivePads() > 0,
               "dropped song loads and auto-chops (" << p.getNumActivePads() << " pads, " << p.getSample()->bpm << " BPM est.)");
    }

#if SLICECRATE_ENABLE_STEMS
    if (StemSplitter::isInstalled())
    {
        p.loadRecord (0);
        pump (p);
        StemSplitter::getCacheFolderFor (p.getSample()->record).deleteRecursively();
        p.loadRecord (0);
        pump (p);
        CHECK (! p.getSample()->hasStems(), "record starts without stems");
        p.splitStems();
        for (int i = 0; i < 3000 && p.isSplitting(); ++i)
            juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
        CHECK (p.getSample()->hasStems(), "split stems works (status: " << p.getSplitStatus() << ")");
        p.setStemSolo (StemSplitter::drums, true);
        float drums = render (p, SliceCrateProcessor::baseNote, 40);
        p.setStemSolo (StemSplitter::drums, false);
        p.setStemSolo (StemSplitter::vox, true);
        float vox = render (p, SliceCrateProcessor::baseNote, 40);
        p.setStemSolo (StemSplitter::vox, false);
        CHECK (drums > vox * 2.0f && vox > 0.0f, "soloing stems changes what plays (drums " << drums << ", vox " << vox << ")");
        p.loadRecord (1);
        pump (p);
        p.loadRecord (0);
        pump (p);
        CHECK (p.getSample()->hasStems(), "stems come back from the cache on reload");
    }
    else
        std::cout << "skip: stem splitter not installed\n";
#endif

    std::cout << (failures == 0 ? "\nALL PASSED\n" : "\nSOME FAILED\n");
    return failures == 0 ? 0 : 1;
}
