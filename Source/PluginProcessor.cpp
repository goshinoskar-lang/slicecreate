#include "PluginProcessor.h"
#include "PluginEditor.h"

SliceCrateProcessor::SliceCrateProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      params (*this, nullptr, "PARAMS", createLayout())
{
    bgFormatManager.registerBasicFormats();
    pitchParam = params.getRawParameterValue ("pitch");
    gainParam = params.getRawParameterValue ("gain");
    modeParam = params.getRawParameterValue ("mode");
    gateParam = params.getRawParameterValue ("gate");
    chokeParam = params.getRawParameterValue ("choke");
    syncParam = params.getRawParameterValue ("sync");
    drumGainParam = params.getRawParameterValue ("drumGain");
    drumModeParam = params.getRawParameterValue ("drumMode");
    lockParam = params.getRawParameterValue ("lock");
    linkParam = params.getRawParameterValue ("link");

    for (auto& d : decks)
    {
        for (auto& p : d.padPlayhead)
            p = -1.0f;
        for (auto& g : d.stemGains)
            g = 1.0f;
    }
    decks[drumDeck].chopMode = ChopMode::Grid; // breaks chop best on the beat grid

    library.onChanged = [this] { sendChangeMessage(); };

    // Start with a random record on the sample deck and a random break on the drums deck
    loadIndexInto (drumDeck, library.randomIndex ({}, -1, rng, 1));
    loadIndexInto (sampleDeck, library.randomIndex ({}, -1, rng, 0));
}

SliceCrateProcessor::~SliceCrateProcessor()
{
    splitterPool.removeAllJobs (true, 10000); // jobs poll shouldExit() and kill Demucs
    loader.removeAllJobs (true, 4000);
}

juce::AudioProcessorValueTreeState::ParameterLayout SliceCrateProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;
    l.add (std::make_unique<AudioParameterInt> (ParameterID { "pitch", 1 }, "Pitch", -12, 12, 0,
                                                AudioParameterIntAttributes().withLabel ("st")));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "gain", 1 }, "Gain", NormalisableRange<float> (-24.0f, 6.0f, 0.1f), 0.0f,
                                                  AudioParameterFloatAttributes().withLabel ("dB")));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "mode", 1 }, "Play Mode", StringArray { "Loop", "One-shot" }, 0));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "gate", 1 }, "Gate", true));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "choke", 1 }, "Choke", true));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "sync", 1 }, "Sync to Host Tempo", false));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "drumGain", 1 }, "Drum Level", NormalisableRange<float> (-24.0f, 6.0f, 0.1f), -3.0f,
                                                  AudioParameterFloatAttributes().withLabel ("dB")));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "drumMode", 1 }, "Drum Play Mode", StringArray { "Loop", "One-shot" }, 0));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "lock", 1 }, "Lock Drums to Sample Tempo", true));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "link", 1 }, "Link Drums to Sample Pads", false));
    return l;
}

bool SliceCrateProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void SliceCrateProcessor::prepareToPlay (double sampleRate, int)
{
    hostRate = sampleRate;
    for (auto& v : voices)
        v = {};
    heldSampleNotes = 0;
    uiKeyboard.reset();
}

void SliceCrateProcessor::setEditDeck (int d)
{
    editDeck = juce::jlimit (0, numDecks - 1, d);
    sendChangeMessage();
}

// ============================================================================ loading
void SliceCrateProcessor::pushHistory (int d)
{
    auto& dk = decks[(size_t) d];
    auto s = dk.uiSample;
    if (s == nullptr)
        return;
    HistoryEntry e { s->record, {}, dk.chopMode, dk.numSlices, dk.currentIndex };
    for (int i = 0; i < dk.activePads.load(); ++i)
        e.slices.push_back ({ dk.padStart[(size_t) i].load(), dk.padEnd[(size_t) i].load() });
    dk.history.push_back (std::move (e));
    if (dk.history.size() > 50)
        dk.history.erase (dk.history.begin());
}

void SliceCrateProcessor::goBack()
{
    auto& dk = deck();
    if (dk.history.empty())
        return;
    auto e = dk.history.back();
    dk.history.pop_back();
    dk.chopMode = e.mode;
    dk.numSlices = e.numSlices;
    dk.currentIndex = e.index;
    startLoad (editDeck, e.record, e.slices);
}

void SliceCrateProcessor::digRandom (const juce::String& genre)
{
    // Drums deck digs breaks, unless you pick a genre (then it grabs that record's drums)
    const int kind = genre.isNotEmpty() ? -1 : (editDeck == drumDeck ? 1 : 0);
    auto idx = library.randomIndex (genre, deck().currentIndex, rng, kind);
    if (idx >= 0)
        loadRecord (idx);
}

void SliceCrateProcessor::stepRecord (int delta)
{
    auto idx = library.stepIndex (deck().currentIndex, delta, editDeck == drumDeck ? 1 : 0);
    if (idx >= 0)
        loadRecord (idx);
}

void SliceCrateProcessor::loadRecord (int libraryIndex)
{
    loadIndexInto (editDeck, libraryIndex);
}

void SliceCrateProcessor::loadIndexInto (int d, int libraryIndex)
{
    if (! juce::isPositiveAndBelow (libraryIndex, library.getRecords().size()))
        return;
    pushHistory (d);
    decks[(size_t) d].currentIndex = libraryIndex;
    startLoad (d, library.getRecords()[libraryIndex], {});
}

void SliceCrateProcessor::loadFile (const juce::File& file)
{
    pushHistory (editDeck);
    auto inCrate = library.addToCrate (file); // keep dropped songs so DIG finds them later
    deck().currentIndex = library.indexOf (inCrate.getFullPathName());
    startLoad (editDeck, Library::recordForFile (inCrate), {});
}

void SliceCrateProcessor::startLoad (int d, const Record& r, std::vector<Slice> restoredSlices)
{
    auto& dk = decks[(size_t) d];
    const int gen = ++dk.loadGeneration;
    dk.loading = true;
    sendChangeMessage();

    juce::WeakReference<SliceCrateProcessor> weak (this);
    loader.addJob ([this, weak, d, r, gen, restoredSlices = std::move (restoredSlices)]
    {
        // `this` is only touched here for the format manager, which the
        // destructor keeps alive by waiting for this job to finish.
        auto loaded = Library::load (r, bgFormatManager);
        juce::MessageManager::callAsync ([weak, d, loaded, gen, restoredSlices]
        {
            auto* self = weak.get();
            if (self == nullptr)
                return;
            auto& dk2 = self->decks[(size_t) d];
            if (gen != dk2.loadGeneration.load())
                return; // a newer load superseded this one
            dk2.loading = false;
            if (loaded != nullptr)
                self->setSample (d, loaded, restoredSlices.empty() ? nullptr : &restoredSlices);
            self->sendChangeMessage();
        });
    });
}

void SliceCrateProcessor::setSample (int d, SampleData::Ptr s, const std::vector<Slice>* restoredSlices)
{
    auto& dk = decks[(size_t) d];
    SampleData::Ptr old = dk.uiSample; // released at the end of this function, on the message thread
    dk.uiSample = s;
    {
        const juce::SpinLock::ScopedLockType sl (sampleLock);
        dk.sample = s;
    }
    dk.resetVoices = true;

    // A full song on the drums deck: if it has stems, play just its drums
    if (d == drumDeck && s != nullptr && ! s->record.drums && s->hasStems() && restoredSlices == nullptr)
    {
        dk.stemSolo.fill (false);
        dk.stemSolo[(size_t) StemSplitter::drums] = true;
        updateStemGains (d);
    }

    if (restoredSlices != nullptr)
        applySlices (d, *restoredSlices);
    else
        rechopDeck (d);
}

Chopper::Context SliceCrateProcessor::getChopContext() const
{
    Chopper::Context c;
    if (auto s = getSample())
    {
        c.totalLength = s->audio.getNumSamples();
        c.sampleRate = s->sampleRate;
        c.bpm = s->bpm;
        c.firstBeat = s->firstBeat;
        c.onsets = &s->onsets; // owned by uiSample, which outlives any use in rechop()
    }
    return c;
}

// ============================================================================ chopping
void SliceCrateProcessor::setChopMode (ChopMode m)
{
    deck().chopMode = m;
    rechop();
}

void SliceCrateProcessor::setNumSlices (int n)
{
    deck().numSlices = juce::jlimit (1, numPads, n);
    rechop();
}

void SliceCrateProcessor::rechop()
{
    rechopDeck (editDeck);
}

void SliceCrateProcessor::rechopDeck (int d)
{
    auto& dk = decks[(size_t) d];
    auto s = dk.uiSample;
    if (s == nullptr)
        return;
    Chopper::Context ctx;
    ctx.totalLength = s->audio.getNumSamples();
    ctx.sampleRate = s->sampleRate;
    ctx.bpm = s->bpm;
    ctx.firstBeat = s->firstBeat;
    ctx.onsets = &s->onsets;
    applySlices (d, Chopper::chop (ctx, dk.chopMode, dk.numSlices, rng));
}

void SliceCrateProcessor::applySlices (int d, const std::vector<Slice>& slices)
{
    auto& dk = decks[(size_t) d];
    const int n = juce::jmin ((int) slices.size(), numPads);
    for (int i = 0; i < numPads; ++i)
    {
        dk.padStart[(size_t) i] = i < n ? slices[(size_t) i].start : 0;
        dk.padEnd[(size_t) i] = i < n ? slices[(size_t) i].end : 0;
    }
    dk.activePads = n;
    sendChangeMessage();
}

Slice SliceCrateProcessor::getPad (int pad) const
{
    if (! juce::isPositiveAndBelow (pad, numPads))
        return {};
    return { deck().padStart[(size_t) pad].load(), deck().padEnd[(size_t) pad].load() };
}

void SliceCrateProcessor::setPad (int pad, Slice s)
{
    auto smp = getSample();
    if (smp == nullptr || ! juce::isPositiveAndBelow (pad, numPads))
        return;
    auto& dk = deck();
    const auto len = (juce::int64) smp->audio.getNumSamples();
    const auto minLen = (juce::int64) (0.02 * smp->sampleRate);
    s.start = juce::jlimit ((juce::int64) 0, len - minLen, s.start);
    s.end = juce::jlimit (s.start + minLen, len, s.end);
    dk.padStart[(size_t) pad] = s.start;
    dk.padEnd[(size_t) pad] = s.end;
    if (pad >= dk.activePads)
        dk.activePads = pad + 1;
    sendChangeMessage();
}

void SliceCrateProcessor::scalePad (int pad, double factor)
{
    auto s = getPad (pad);
    if (s.length() <= 0)
        return;
    s.end = s.start + (juce::int64) ((double) s.length() * factor);
    setPad (pad, s);
}

void SliceCrateProcessor::nudgePad (int pad, int beats)
{
    auto s = getPad (pad);
    auto smp = getSample();
    if (s.length() <= 0 || smp == nullptr)
        return;
    auto delta = (juce::int64) (beats * getChopContext().samplesPerBeat());
    auto len = s.length(); // move the whole region, keeping its length
    s.start = juce::jlimit ((juce::int64) 0, (juce::int64) smp->audio.getNumSamples() - len, s.start + delta);
    s.end = s.start + len;
    setPad (pad, s);
}

void SliceCrateProcessor::playPadFromUI (int pad, bool down)
{
    const int note = baseNoteFor (editDeck) + pad;
    if (down)
        uiKeyboard.noteOn (1, note, 0.9f);
    else
        uiKeyboard.noteOff (1, note, 0.0f);
}

bool SliceCrateProcessor::isDeckPlaying (int d) const
{
    for (auto& p : decks[(size_t) d].padPlayhead)
        if (p.load() >= 0.0f)
            return true;
    return false;
}

// ============================================================================ stems
juce::String SliceCrateProcessor::getSplitStatus() const
{
    const juce::ScopedLock sl (statusLock);
    return splitStatus;
}

void SliceCrateProcessor::setStatus (const juce::String& s)
{
    {
        const juce::ScopedLock sl (statusLock);
        splitStatus = s;
    }
    sendChangeMessage();
}

void SliceCrateProcessor::setStemMute (int stem, bool m)
{
    deck().stemMute[(size_t) stem] = m;
    updateStemGains (editDeck);
}

void SliceCrateProcessor::setStemSolo (int stem, bool s)
{
    deck().stemSolo[(size_t) stem] = s;
    updateStemGains (editDeck);
}

void SliceCrateProcessor::updateStemGains (int d)
{
    auto& dk = decks[(size_t) d];
    const bool anySolo = std::any_of (dk.stemSolo.begin(), dk.stemSolo.end(), [] (bool b) { return b; });
    for (size_t i = 0; i < dk.stemGains.size(); ++i)
        dk.stemGains[i] = (anySolo ? dk.stemSolo[i] : ! dk.stemMute[i]) ? 1.0f : 0.0f;
    sendChangeMessage();
}

void SliceCrateProcessor::splitStems()
{
    auto s = getSample();
    if (! StemSplitter::isEnabled() || s == nullptr || s->hasStems() || splitting)
        return;
    splitting = true;
    splitProgress = 0.0f;
    setStatus ("STARTING");
    const int d = editDeck;

    juce::WeakReference<SliceCrateProcessor> weak (this);
    splitterPool.addJob ([this, weak, s, d]
    {
        SampleData::Ptr copy = new SampleData (*s); // never modify the one the audio thread plays
        StemSplitter::Progress progress;
        progress.update = [this] (float p, const juce::String& msg) { splitProgress = p; setStatus (msg); };
        progress.shouldCancel = [] { auto* job = juce::ThreadPoolJob::getCurrentThreadPoolJob(); return job != nullptr && job->shouldExit(); };
        auto error = StemSplitter::split (*copy, bgFormatManager, progress);

        juce::MessageManager::callAsync ([weak, copy, error, d]
        {
            auto* self = weak.get();
            if (self == nullptr)
                return;
            self->splitting = false;
            auto& dk = self->decks[(size_t) d];
            auto current = dk.uiSample;
            if (error.isEmpty() && current != nullptr && current->record.id == copy->record.id)
            {
                // Swap in the version with stems, keeping the current chops
                std::vector<Slice> slices;
                for (int i = 0; i < dk.activePads.load(); ++i)
                    slices.push_back ({ dk.padStart[(size_t) i].load(), dk.padEnd[(size_t) i].load() });
                self->setSample (d, copy, &slices);
                if (d == drumDeck && ! copy->record.drums)
                {
                    dk.stemSolo.fill (false);
                    dk.stemSolo[(size_t) StemSplitter::drums] = true;
                    self->updateStemGains (d);
                }
                self->setStatus ("STEMS READY");
            }
            else
            {
                self->setStatus (error.isEmpty() ? "" : error);
            }
        });
    });
}

// ============================================================================ export
juce::File SliceCrateProcessor::getExportFolder()
{
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("SliceCrate Exports");
}

// Mix `len` samples of a deck's region (with its stem gains) into `out`, reading at `step`
// source samples per output sample, looping the region. Linear interpolation is fine offline.
static void mixRegion (juce::AudioBuffer<float>& out, const SampleData& s, Slice region, double step, float gain,
                       const std::array<std::atomic<float>, StemSplitter::numStems>& stemGains)
{
    std::vector<std::pair<const juce::AudioBuffer<float>*, float>> srcs;
    if (s.hasStems())
    {
        for (size_t st = 0; st < s.stems.size(); ++st)
            if (stemGains[st].load() > 0.0f)
                srcs.push_back ({ &s.stems[st], stemGains[st].load() * gain });
    }
    else
        srcs.push_back ({ &s.audio, gain });

    const auto total = (juce::int64) s.audio.getNumSamples();
    const double rlen = (double) region.length();
    for (auto& [buf, g] : srcs)
        for (int ch = 0; ch < 2; ++ch)
        {
            const float* d = buf->getReadPointer (ch);
            float* o = out.getWritePointer (ch);
            double pos = 0.0;
            for (int i = 0; i < out.getNumSamples(); ++i)
            {
                const double p = (double) region.start + std::fmod (pos, rlen);
                const auto i0 = juce::jlimit ((juce::int64) 0, total - 1, (juce::int64) p);
                const auto i1 = juce::jmin (total - 1, i0 + 1);
                const float t = (float) (p - (double) i0);
                o[i] += g * (d[i0] + t * (d[i1] - d[i0]));
                pos += step;
            }
        }
}

double SliceCrateProcessor::drumTargetBpm (bool includePitch) const
{
    auto s0 = decks[sampleDeck].uiSample, s1 = decks[drumDeck].uiSample;
    if (s1 == nullptr)
        return 120.0;
    if (lockParam->load() > 0.5f && s0 != nullptr)
        return s0->bpm * (includePitch ? std::pow (2.0, pitchParam->load() / 12.0) : 1.0);
    return s1->bpm;
}

juce::File SliceCrateProcessor::exportPad (int pad)
{
    auto& dk = deck();
    auto s = getSample();
    auto region = getPad (pad);
    if (s == nullptr || region.length() <= 0)
        return {};

    // Mix in the linked drum loop when exporting a sample pad with LINK on
    auto drums = decks[drumDeck].uiSample;
    const Slice drumRegion { decks[drumDeck].padStart[(size_t) linkPad.load()].load(), decks[drumDeck].padEnd[(size_t) linkPad.load()].load() };
    const bool withDrums = editDeck == sampleDeck && linkParam->load() > 0.5f && drums != nullptr
                           && linkPad.load() < decks[drumDeck].activePads.load() && drumRegion.length() > 0;

    auto folder = getExportFolder();
    folder.createDirectory();
    juce::String stemTag;
    if (s->hasStems())
        for (int st = 0; st < StemSplitter::numStems; ++st)
            if (dk.stemGains[(size_t) st].load() > 0.0f)
                stemTag << " " << juce::String (StemSplitter::stemName (st)).toLowerCase();
    auto name = juce::File::createLegalFileName (s->record.title + " - " + (editDeck == drumDeck ? "drum pad " : "pad ") + juce::String (pad + 1)
                                                 + (s->hasStems() && stemTag.trim() != "vox drums bass music" ? " -" + stemTag : juce::String())
                                                 + (withDrums ? " + drums" : "")
                                                 + " (" + juce::String (juce::roundToInt (s->bpm)) + " bpm)");
    auto file = folder.getChildFile (name + ".wav");
    file.deleteFile();

    juce::WavAudioFormat wav;
    auto stream = file.createOutputStream();
    if (stream == nullptr)
        return {};
    std::unique_ptr<juce::OutputStream> os (stream.release());
    auto writer = wav.createWriterFor (os, juce::AudioFormatWriterOptions()
                                               .withSampleRate (s->sampleRate)
                                               .withNumChannels (2)
                                               .withBitsPerSample (24));
    if (writer == nullptr)
        return {};

    juce::AudioBuffer<float> out (2, (int) region.length());
    out.clear();
    mixRegion (out, *s, region, 1.0, 1.0f, dk.stemGains);
    if (withDrums)
    {
        // Drums at the sample's tempo (tape style), resampled to the sample's rate
        const double step = (drums->sampleRate / s->sampleRate) * (drumTargetBpm (false) / drums->bpm);
        mixRegion (out, *drums, drumRegion, step, juce::Decibels::decibelsToGain (drumGainParam->load()), decks[drumDeck].stemGains);
        const float peak = out.getMagnitude (0, out.getNumSamples());
        if (peak > 0.98f)
            out.applyGain (0.98f / peak);
    }

    // Tiny fades so the slice doesn't click when dropped onto a clip
    const int fade = juce::jmin (out.getNumSamples() / 4, (int) (0.003 * s->sampleRate));
    out.applyGainRamp (0, fade, 0.0f, 1.0f);
    out.applyGainRamp (out.getNumSamples() - fade, fade, 1.0f, 0.0f);
    writer->writeFromAudioSampleBuffer (out, 0, out.getNumSamples());
    return file;
}

// ============================================================================ audio
bool SliceCrateProcessor::deckLoops (int d) const
{
    return (d == drumDeck ? drumModeParam : modeParam)->load() < 0.5f;
}

bool SliceCrateProcessor::deckGates (int d) const
{
    return d == drumDeck || gateParam->load() > 0.5f;
}

void SliceCrateProcessor::startVoice (int d, int pad, int note, float velocity, bool linked)
{
    // Choke: a new hit cuts the rest of its deck (classic chop behaviour); otherwise only the same pad retriggers
    const bool choke = chokeParam->load() > 0.5f;
    for (auto& v : voices)
        if (v.active && v.deck == d && (choke || v.pad == pad))
            v.releasing = true;

    Voice* target = nullptr;
    for (auto& v : voices)
        if (! v.active)
        {
            target = &v;
            break;
        }
    if (target == nullptr) // steal the quietest
    {
        target = &voices[0];
        for (auto& v : voices)
            if (v.env < target->env)
                target = &v;
    }

    auto& dk = decks[(size_t) d];
    target->active = true;
    target->held = true;
    target->releasing = false;
    target->linked = linked;
    target->deck = d;
    target->pad = pad;
    target->note = note;
    target->pos = (double) dk.padStart[(size_t) pad].load();
    target->velocity = 0.35f + 0.65f * velocity;
    target->env = 0.0f;
}

void SliceCrateProcessor::handleNoteOn (int note, float velocity)
{
    const int d = (note - baseNote) / numPads;
    const int pad = (note - baseNote) % numPads;
    if (note < baseNote || d >= numDecks || ! juce::isPositiveAndBelow (pad, decks[(size_t) d].activePads.load()))
        return;

    startVoice (d, pad, note, velocity, false);

    if (d == sampleDeck)
    {
        ++heldSampleNotes;
        // LINK: keep the selected drum loop running while sample pads are played
        const int lp = linkPad.load();
        if (linkParam->load() > 0.5f && decks[drumDeck].sample != nullptr && lp < decks[drumDeck].activePads.load())
        {
            bool running = false;
            for (auto& v : voices)
                running = running || (v.active && v.linked && ! v.releasing);
            if (! running)
                startVoice (drumDeck, lp, -1, velocity, true);
        }
    }
}

void SliceCrateProcessor::handleNoteOff (int note)
{
    for (auto& v : voices)
        if (v.active && v.held && ! v.linked && v.note == note)
        {
            v.held = false;
            if (deckLoops (v.deck) || deckGates (v.deck))
                v.releasing = true;
        }

    if (note >= baseNote && note < baseNote + numPads)
    {
        heldSampleNotes = juce::jmax (0, heldSampleNotes - 1);
        if (heldSampleNotes == 0)
            for (auto& v : voices)
                if (v.active && v.linked)
                {
                    v.held = false;
                    v.releasing = true;
                }
    }
}

static inline float hermite (const float* d, juce::int64 len, double pos)
{
    auto i = (juce::int64) pos;
    auto t = (float) (pos - (double) i);
    auto at = [&] (juce::int64 k) { return d[juce::jlimit ((juce::int64) 0, len - 1, k)]; };
    float y0 = at (i - 1), y1 = at (i), y2 = at (i + 1), y3 = at (i + 2);
    float c1 = 0.5f * (y2 - y0);
    float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + y1;
}

void SliceCrateProcessor::renderVoices (juce::AudioBuffer<float>& out, int start, int num, const std::array<double, numDecks>& rates)
{
    const float attackStep = 1.0f / (float) (0.002 * hostRate);
    const float releaseStep = 1.0f / (float) (0.012 * hostRate);
    float* outL = out.getWritePointer (0);
    float* outR = out.getWritePointer (1);

    // Per-deck sources: the full record, or just its audible stems
    struct Src
    {
        std::array<const float*, 4> l {}, r {};
        std::array<float, 4> g {};
        int n = 0;
        juce::int64 len = 0;
        float gain = 1.0f;
        double edgeFade = 0.0;
    };
    std::array<Src, numDecks> srcs;
    for (int d = 0; d < numDecks; ++d)
    {
        auto& dk = decks[(size_t) d];
        auto& sc = srcs[(size_t) d];
        if (dk.sample == nullptr)
            continue;
        const auto& s = *dk.sample;
        sc.len = s.audio.getNumSamples();
        sc.edgeFade = 0.003 * s.sampleRate; // micro-fade at slice edges (in source samples)
        sc.gain = juce::Decibels::decibelsToGain ((d == drumDeck ? drumGainParam : gainParam)->load());
        if (s.hasStems())
        {
            for (size_t st = 0; st < s.stems.size(); ++st)
                if (auto sg = dk.stemGains[st].load(); sg > 0.0f)
                {
                    sc.l[(size_t) sc.n] = s.stems[st].getReadPointer (0);
                    sc.r[(size_t) sc.n] = s.stems[st].getReadPointer (1);
                    sc.g[(size_t) sc.n++] = sg;
                }
        }
        else
        {
            sc.l[0] = s.audio.getReadPointer (0);
            sc.r[0] = s.audio.getReadPointer (1);
            sc.g[0] = 1.0f;
            sc.n = 1;
        }
    }

    for (auto& v : voices)
    {
        if (! v.active)
            continue;
        auto& dk = decks[(size_t) v.deck];
        const auto& sc = srcs[(size_t) v.deck];
        const auto ps = dk.padStart[(size_t) v.pad].load();
        const auto pe = juce::jmin (dk.padEnd[(size_t) v.pad].load(), sc.len);
        if (dk.sample == nullptr || pe - ps < 4)
        {
            v.active = false;
            continue;
        }
        const bool loop = v.linked || deckLoops (v.deck);
        const double rate = rates[(size_t) v.deck];

        for (int i = start; i < start + num; ++i)
        {
            if (v.releasing)
            {
                v.env -= releaseStep;
                if (v.env <= 0.0f)
                {
                    v.active = false;
                    break;
                }
            }
            else if (v.env < 1.0f)
            {
                v.env = juce::jmin (1.0f, v.env + attackStep);
            }

            if (v.pos >= (double) pe)
            {
                if (loop && v.held)
                    v.pos = (double) ps + std::fmod (v.pos - (double) ps, (double) (pe - ps));
                else
                {
                    v.active = false;
                    break;
                }
            }

            const double distEdge = juce::jmin (v.pos - (double) ps, (double) pe - v.pos);
            const float edge = distEdge < sc.edgeFade ? (float) juce::jmax (0.0, distEdge / sc.edgeFade) : 1.0f;
            const float g = sc.gain * v.velocity * v.env * edge;
            for (int k = 0; k < sc.n; ++k)
            {
                outL[i] += g * sc.g[(size_t) k] * hermite (sc.l[(size_t) k], sc.len, v.pos);
                outR[i] += g * sc.g[(size_t) k] * hermite (sc.r[(size_t) k], sc.len, v.pos);
            }
            v.pos += rate;
        }
    }
}

void SliceCrateProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();
    const int numSamples = buffer.getNumSamples();
    uiKeyboard.processNextMidiBuffer (midi, 0, numSamples, true);

    const juce::SpinLock::ScopedTryLockType sl (sampleLock);
    if (! sl.isLocked())
        return;

    for (auto& dk : decks)
        if (dk.resetVoices.exchange (false))
            for (auto& v : voices)
                if (&decks[(size_t) v.deck] == &dk)
                    v.active = false;

    // Playback rates, tape style (pitch and speed move together)
    double hostBpm = 0.0;
    if (syncParam->load() > 0.5f)
        if (auto* ph = getPlayHead())
            if (auto pos = ph->getPosition())
                if (auto bpm = pos->getBpm())
                    hostBpm = *bpm > 20.0 ? *bpm : 0.0;

    const double pitchRatio = std::pow (2.0, pitchParam->load() / 12.0);
    std::array<double, numDecks> rates { 1.0, 1.0 };
    const auto* s0 = decks[sampleDeck].sample.get();
    const auto* s1 = decks[drumDeck].sample.get();
    if (s0 != nullptr)
        rates[sampleDeck] = s0->sampleRate / hostRate * pitchRatio * (hostBpm > 0.0 ? hostBpm / s0->bpm : 1.0);
    if (s1 != nullptr)
    {
        // Drums follow the host when synced, otherwise the sample's (pitched) tempo when locked
        double target = s1->bpm;
        if (hostBpm > 0.0)
            target = hostBpm;
        else if (lockParam->load() > 0.5f && s0 != nullptr)
            target = s0->bpm * pitchRatio;
        rates[drumDeck] = s1->sampleRate / hostRate * target / juce::jmax (20.0, s1->bpm);
    }

    int cursor = 0;
    for (const auto meta : midi)
    {
        const auto msg = meta.getMessage();
        const int at = juce::jlimit (0, numSamples, meta.samplePosition);
        if (at > cursor)
        {
            renderVoices (buffer, cursor, at - cursor, rates);
            cursor = at;
        }
        if (msg.isNoteOn())
            handleNoteOn (msg.getNoteNumber(), msg.getFloatVelocity());
        else if (msg.isNoteOff())
            handleNoteOff (msg.getNoteNumber());
        else if (msg.isAllNotesOff() || msg.isAllSoundOff())
        {
            for (auto& v : voices)
                v.releasing = true;
            heldSampleNotes = 0;
        }
    }
    if (cursor < numSamples)
        renderVoices (buffer, cursor, numSamples - cursor, rates);

    // Playheads for the UI (latest voice per pad)
    std::array<std::array<float, numPads>, numDecks> heads;
    for (auto& h : heads)
        h.fill (-1.0f);
    for (auto& v : voices)
        if (v.active && ! v.releasing)
            heads[(size_t) v.deck][(size_t) v.pad] = (float) v.pos;
    for (int d = 0; d < numDecks; ++d)
        for (int p = 0; p < numPads; ++p)
            decks[(size_t) d].padPlayhead[(size_t) p] = heads[(size_t) d][(size_t) p];
}

// ============================================================================ state
juce::ValueTree SliceCrateProcessor::deckState (int d) const
{
    const auto& dk = decks[(size_t) d];
    juce::ValueTree t ("Deck");
    t.setProperty ("index", d, nullptr);
    if (dk.uiSample != nullptr)
        t.setProperty ("record", dk.uiSample->record.id, nullptr);
    t.setProperty ("chopMode", (int) dk.chopMode, nullptr);
    t.setProperty ("numSlices", dk.numSlices, nullptr);
    juce::String mutes, solos;
    for (int i = 0; i < StemSplitter::numStems; ++i)
    {
        mutes << (dk.stemMute[(size_t) i] ? "1" : "0");
        solos << (dk.stemSolo[(size_t) i] ? "1" : "0");
    }
    t.setProperty ("stemMute", mutes, nullptr);
    t.setProperty ("stemSolo", solos, nullptr);
    juce::ValueTree pads ("Pads");
    for (int i = 0; i < dk.activePads.load(); ++i)
    {
        juce::ValueTree p ("Pad");
        p.setProperty ("start", (juce::int64) dk.padStart[(size_t) i].load(), nullptr);
        p.setProperty ("end", (juce::int64) dk.padEnd[(size_t) i].load(), nullptr);
        pads.appendChild (p, nullptr);
    }
    t.appendChild (pads, nullptr);
    return t;
}

void SliceCrateProcessor::restoreDeck (int d, const juce::ValueTree& t)
{
    auto& dk = decks[(size_t) d];
    dk.chopMode = (ChopMode) juce::jlimit (0, 2, (int) t.getProperty ("chopMode", 0));
    dk.numSlices = juce::jlimit (1, numPads, (int) t.getProperty ("numSlices", 8));
    auto mutes = t.getProperty ("stemMute", "0000").toString(), solos = t.getProperty ("stemSolo", "0000").toString();
    for (int i = 0; i < StemSplitter::numStems; ++i)
    {
        dk.stemMute[(size_t) i] = mutes[i] == '1';
        dk.stemSolo[(size_t) i] = solos[i] == '1';
    }
    updateStemGains (d);

    std::vector<Slice> slices;
    for (auto pad : t.getChildWithName ("Pads"))
        slices.push_back ({ (juce::int64) pad.getProperty ("start"), (juce::int64) pad.getProperty ("end") });

    auto id = t.getProperty ("record").toString();
    if (id.isEmpty())
        return;
    auto idx = library.indexOf (id);
    Record r;
    if (idx >= 0)
        r = library.getRecords()[idx];
    else if (! id.startsWith ("builtin:") && juce::File (id).existsAsFile())
        r = Library::recordForFile (juce::File (id));
    else
        return; // record went missing: keep whatever is loaded
    dk.currentIndex = idx;
    startLoad (d, r, slices); // empty slices -> fresh chop
}

void SliceCrateProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    juce::ValueTree root ("SliceCrate");
    root.setProperty ("version", 2, nullptr);
    root.setProperty ("linkPad", linkPad.load(), nullptr);
    root.setProperty ("editDeck", editDeck, nullptr);
    root.appendChild (params.copyState(), nullptr);
    for (int d = 0; d < numDecks; ++d)
        root.appendChild (deckState (d), nullptr);
    if (auto xml = root.createXml())
        copyXmlToBinary (*xml, destData);
}

void SliceCrateProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr)
        return;
    auto root = juce::ValueTree::fromXml (*xml);
    if (! root.hasType ("SliceCrate"))
        return;

    auto p = root.getChildWithName (params.state.getType());
    if (p.isValid())
        params.replaceState (p);
    linkPad = juce::jlimit (0, numPads - 1, (int) root.getProperty ("linkPad", 0));
    editDeck = juce::jlimit (0, numDecks - 1, (int) root.getProperty ("editDeck", 0));

    if ((int) root.getProperty ("version", 1) < 2)
    {
        restoreDeck (sampleDeck, root); // v1 sessions: one deck, stored at the top level
        return;
    }
    for (auto t : root)
        if (t.hasType ("Deck"))
            restoreDeck (juce::jlimit (0, numDecks - 1, (int) t.getProperty ("index", 0)), t);
}

juce::AudioProcessorEditor* SliceCrateProcessor::createEditor()
{
    return new SliceCrateEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SliceCrateProcessor();
}
