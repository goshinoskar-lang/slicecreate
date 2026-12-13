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
    for (auto& p : padPlayhead)
        p = -1.0f;
    for (auto& g : stemGains)
        g = 1.0f;

    library.onChanged = [this] { sendChangeMessage(); };

    // Start with a random built-in record so there's something to play right away
    digRandom ({});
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
    uiKeyboard.reset();
}

// ============================================================================ loading
void SliceCrateProcessor::pushHistory()
{
    auto s = getSample();
    if (s == nullptr)
        return;
    HistoryEntry e { s->record, {}, chopMode, numSlices, currentIndex };
    for (int i = 0; i < activePads.load(); ++i)
        e.slices.push_back (getPad (i));
    history.push_back (std::move (e));
    if (history.size() > 50)
        history.erase (history.begin());
}

void SliceCrateProcessor::goBack()
{
    if (history.empty())
        return;
    auto e = history.back();
    history.pop_back();
    chopMode = e.mode;
    numSlices = e.numSlices;
    currentIndex = e.index;
    startLoad (e.record, e.slices);
}

void SliceCrateProcessor::digRandom (const juce::String& genre)
{
    auto idx = library.randomIndex (genre, currentIndex, rng);
    if (idx >= 0)
        loadRecord (idx);
}

void SliceCrateProcessor::stepRecord (int delta)
{
    auto n = library.getRecords().size();
    if (n == 0)
        return;
    loadRecord (((currentIndex < 0 ? 0 : currentIndex) + delta + n) % n);
}

void SliceCrateProcessor::loadRecord (int libraryIndex)
{
    if (! juce::isPositiveAndBelow (libraryIndex, library.getRecords().size()))
        return;
    pushHistory();
    currentIndex = libraryIndex;
    startLoad (library.getRecords()[libraryIndex], {});
}

void SliceCrateProcessor::loadFile (const juce::File& file)
{
    pushHistory();
    auto inCrate = library.addToCrate (file); // keep dropped songs so DIG finds them later
    currentIndex = library.indexOf (inCrate.getFullPathName());
    startLoad (Library::recordForFile (inCrate), {});
}

void SliceCrateProcessor::startLoad (const Record& r, std::vector<Slice> restoredSlices)
{
    const int gen = ++loadGeneration;
    loading = true;
    sendChangeMessage();

    juce::WeakReference<SliceCrateProcessor> weak (this);
    loader.addJob ([this, weak, r, gen, restoredSlices = std::move (restoredSlices)]
    {
        // `this` is only touched here for the format manager, which the
        // destructor keeps alive by waiting for this job to finish.
        auto loaded = Library::load (r, bgFormatManager);
        juce::MessageManager::callAsync ([weak, loaded, gen, restoredSlices]
        {
            auto* self = weak.get();
            if (self == nullptr || gen != self->loadGeneration.load())
                return; // processor gone, or a newer load superseded this one
            self->loading = false;
            if (loaded != nullptr)
                self->setSample (loaded, restoredSlices.empty() ? nullptr : &restoredSlices);
            self->sendChangeMessage();
        });
    });
}

void SliceCrateProcessor::setSample (SampleData::Ptr s, const std::vector<Slice>* restoredSlices)
{
    SampleData::Ptr old = uiSample; // released at the end of this function, on the message thread
    uiSample = s;
    {
        const juce::SpinLock::ScopedLockType sl (sampleLock);
        sample = s;
    }
    resetVoices = true;
    if (restoredSlices != nullptr)
        applySlices (*restoredSlices);
    else
        rechop();
}

SampleData::Ptr SliceCrateProcessor::getSample() const
{
    return uiSample; // message-thread copy: never contends with the audio thread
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
    chopMode = m;
    rechop();
}

void SliceCrateProcessor::setNumSlices (int n)
{
    numSlices = juce::jlimit (1, numPads, n);
    rechop();
}

void SliceCrateProcessor::rechop()
{
    auto s = getSample();
    if (s == nullptr)
        return;
    auto ctx = getChopContext();
    ctx.onsets = &s->onsets;
    applySlices (Chopper::chop (ctx, chopMode, numSlices, rng));
}

void SliceCrateProcessor::applySlices (const std::vector<Slice>& slices)
{
    const int n = juce::jmin ((int) slices.size(), numPads);
    for (int i = 0; i < numPads; ++i)
    {
        padStart[(size_t) i] = i < n ? slices[(size_t) i].start : 0;
        padEnd[(size_t) i] = i < n ? slices[(size_t) i].end : 0;
    }
    activePads = n;
    sendChangeMessage();
}

Slice SliceCrateProcessor::getPad (int pad) const
{
    if (! juce::isPositiveAndBelow (pad, numPads))
        return {};
    return { padStart[(size_t) pad].load(), padEnd[(size_t) pad].load() };
}

void SliceCrateProcessor::setPad (int pad, Slice s)
{
    auto smp = getSample();
    if (smp == nullptr || ! juce::isPositiveAndBelow (pad, numPads))
        return;
    const auto len = (juce::int64) smp->audio.getNumSamples();
    const auto minLen = (juce::int64) (0.02 * smp->sampleRate);
    s.start = juce::jlimit ((juce::int64) 0, len - minLen, s.start);
    s.end = juce::jlimit (s.start + minLen, len, s.end);
    padStart[(size_t) pad] = s.start;
    padEnd[(size_t) pad] = s.end;
    if (pad >= activePads)
        activePads = pad + 1;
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
    if (s.length() <= 0)
        return;
    auto delta = (juce::int64) (beats * getChopContext().samplesPerBeat());
    auto smp = getSample();
    if (smp == nullptr)
        return;
    // Move the whole region, keeping its length
    auto len = s.length();
    s.start = juce::jlimit ((juce::int64) 0, (juce::int64) smp->audio.getNumSamples() - len, s.start + delta);
    s.end = s.start + len;
    setPad (pad, s);
}

void SliceCrateProcessor::playPadFromUI (int pad, bool down)
{
    if (down)
        uiKeyboard.noteOn (1, baseNote + pad, 0.9f);
    else
        uiKeyboard.noteOff (1, baseNote + pad, 0.0f);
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
    stemMute[(size_t) stem] = m;
    updateStemGains();
}

void SliceCrateProcessor::setStemSolo (int stem, bool s)
{
    stemSolo[(size_t) stem] = s;
    updateStemGains();
}

void SliceCrateProcessor::updateStemGains()
{
    const bool anySolo = std::any_of (stemSolo.begin(), stemSolo.end(), [] (bool b) { return b; });
    for (size_t i = 0; i < stemGains.size(); ++i)
        stemGains[i] = (anySolo ? stemSolo[i] : ! stemMute[i]) ? 1.0f : 0.0f;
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

    juce::WeakReference<SliceCrateProcessor> weak (this);
    splitterPool.addJob ([this, weak, s]
    {
        SampleData::Ptr copy = new SampleData (*s); // never modify the one the audio thread plays
        StemSplitter::Progress progress;
        progress.update = [this] (float p, const juce::String& msg) { splitProgress = p; setStatus (msg); };
        progress.shouldCancel = [] { auto* job = juce::ThreadPoolJob::getCurrentThreadPoolJob(); return job != nullptr && job->shouldExit(); };
        auto error = StemSplitter::split (*copy, bgFormatManager, progress);

        juce::MessageManager::callAsync ([weak, copy, error]
        {
            auto* self = weak.get();
            if (self == nullptr)
                return;
            self->splitting = false;
            auto current = self->getSample();
            if (error.isEmpty() && current != nullptr && current->record.id == copy->record.id)
            {
                // Swap in the version with stems, keeping the current chops
                std::vector<Slice> slices;
                for (int i = 0; i < self->activePads.load(); ++i)
                    slices.push_back (self->getPad (i));
                self->setSample (copy, &slices);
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

juce::File SliceCrateProcessor::exportPad (int pad)
{
    auto s = getSample();
    auto region = getPad (pad);
    if (s == nullptr || region.length() <= 0)
        return {};

    auto folder = getExportFolder();
    folder.createDirectory();
    juce::String stemTag;
    if (s->hasStems())
        for (int st = 0; st < StemSplitter::numStems; ++st)
            if (stemGains[(size_t) st].load() > 0.0f)
                stemTag << " " << juce::String (StemSplitter::stemName (st)).toLowerCase();
    auto name = juce::File::createLegalFileName (s->record.title + " - pad " + juce::String (pad + 1)
                                                 + (s->hasStems() && stemTag.trim() != "vox drums bass music" ? " -" + stemTag : juce::String())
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

    // Tiny fades so the slice doesn't click when dropped onto a clip
    juce::AudioBuffer<float> out (2, (int) region.length());
    out.clear();
    for (int ch = 0; ch < 2; ++ch)
    {
        if (s->hasStems())
        {
            for (size_t st = 0; st < s->stems.size(); ++st)
                if (stemGains[st].load() > 0.0f)
                    out.addFrom (ch, 0, s->stems[st], ch, (int) region.start, (int) region.length(), stemGains[st].load());
        }
        else
            out.copyFrom (ch, 0, s->audio, ch, (int) region.start, (int) region.length());
    }
    const int fade = juce::jmin (out.getNumSamples() / 4, (int) (0.003 * s->sampleRate));
    out.applyGainRamp (0, fade, 0.0f, 1.0f);
    out.applyGainRamp (out.getNumSamples() - fade, fade, 1.0f, 0.0f);
    writer->writeFromAudioSampleBuffer (out, 0, out.getNumSamples());
    return file;
}

// ============================================================================ audio
void SliceCrateProcessor::handleNoteOn (int note, float velocity)
{
    const int pad = note - baseNote;
    if (! juce::isPositiveAndBelow (pad, activePads.load()))
        return;

    // Choke: a new hit cuts everything (classic chop behaviour). Otherwise only the same pad retriggers.
    const bool choke = chokeParam->load() > 0.5f;
    for (auto& v : voices)
        if (v.active && (choke || v.pad == pad))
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

    target->active = true;
    target->held = true;
    target->releasing = false;
    target->pad = pad;
    target->note = note;
    target->pos = (double) padStart[(size_t) pad].load();
    target->velocity = 0.35f + 0.65f * velocity;
    target->env = 0.0f;
}

void SliceCrateProcessor::handleNoteOff (int note)
{
    const bool loop = modeParam->load() < 0.5f;
    const bool gate = gateParam->load() > 0.5f;
    for (auto& v : voices)
        if (v.active && v.held && v.note == note)
        {
            v.held = false;
            if (loop || gate)
                v.releasing = true;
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

void SliceCrateProcessor::renderVoices (juce::AudioBuffer<float>& out, int start, int num, const SampleData& s, double rate)
{
    const bool loop = modeParam->load() < 0.5f;
    const float gain = juce::Decibels::decibelsToGain (gainParam->load());
    const float attackStep = 1.0f / (float) (0.002 * hostRate);
    const float releaseStep = 1.0f / (float) (0.012 * hostRate);
    const auto len = (juce::int64) s.audio.getNumSamples();
    // Sources to mix: the full record, or just the audible stems
    std::array<const float*, 4> srcL {}, srcR {};
    std::array<float, 4> srcGain {};
    int numSrc = 0;
    if (s.hasStems())
    {
        for (size_t st = 0; st < s.stems.size(); ++st)
            if (auto sg = stemGains[st].load(); sg > 0.0f)
            {
                srcL[(size_t) numSrc] = s.stems[st].getReadPointer (0);
                srcR[(size_t) numSrc] = s.stems[st].getReadPointer (1);
                srcGain[(size_t) numSrc++] = sg;
            }
    }
    else
    {
        srcL[0] = s.audio.getReadPointer (0);
        srcR[0] = s.audio.getReadPointer (1);
        srcGain[0] = 1.0f;
        numSrc = 1;
    }
    float* outL = out.getWritePointer (0);
    float* outR = out.getWritePointer (1);
    const double edgeFade = 0.003 * s.sampleRate; // micro-fade at slice edges (in source samples)

    for (auto& v : voices)
    {
        if (! v.active)
            continue;
        const auto ps = padStart[(size_t) v.pad].load();
        const auto pe = juce::jmin (padEnd[(size_t) v.pad].load(), len);
        if (pe - ps < 4)
        {
            v.active = false;
            continue;
        }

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
            const float edge = distEdge < edgeFade ? (float) juce::jmax (0.0, distEdge / edgeFade) : 1.0f;
            const float g = gain * v.velocity * v.env * edge;
            for (int k = 0; k < numSrc; ++k)
            {
                outL[i] += g * srcGain[(size_t) k] * hermite (srcL[(size_t) k], len, v.pos);
                outR[i] += g * srcGain[(size_t) k] * hermite (srcR[(size_t) k], len, v.pos);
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
    if (! sl.isLocked() || sample == nullptr)
        return;
    const auto& s = *sample;

    if (resetVoices.exchange (false))
        for (auto& v : voices)
            v.active = false;

    // Playback rate: tape-style (pitch and speed move together)
    double rate = s.sampleRate / hostRate * std::pow (2.0, pitchParam->load() / 12.0);
    if (syncParam->load() > 0.5f)
        if (auto* ph = getPlayHead())
            if (auto pos = ph->getPosition())
                if (auto bpm = pos->getBpm())
                    if (*bpm > 20.0 && s.bpm > 20.0)
                        rate *= *bpm / s.bpm;

    int cursor = 0;
    for (const auto meta : midi)
    {
        const auto msg = meta.getMessage();
        const int at = juce::jlimit (0, numSamples, meta.samplePosition);
        if (at > cursor)
        {
            renderVoices (buffer, cursor, at - cursor, s, rate);
            cursor = at;
        }
        if (msg.isNoteOn())
            handleNoteOn (msg.getNoteNumber(), msg.getFloatVelocity());
        else if (msg.isNoteOff())
            handleNoteOff (msg.getNoteNumber());
        else if (msg.isAllNotesOff() || msg.isAllSoundOff())
            for (auto& v : voices)
                v.releasing = true;
    }
    if (cursor < numSamples)
        renderVoices (buffer, cursor, numSamples - cursor, s, rate);

    // Playheads for the UI (latest voice per pad)
    std::array<float, numPads> heads;
    heads.fill (-1.0f);
    for (auto& v : voices)
        if (v.active && ! v.releasing)
            heads[(size_t) v.pad] = (float) v.pos;
    for (int p = 0; p < numPads; ++p)
        padPlayhead[(size_t) p] = heads[(size_t) p];
}

// ============================================================================ state
void SliceCrateProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = params.copyState();
    juce::ValueTree root ("SliceCrate");
    root.appendChild (state, nullptr);
    if (auto s = getSample())
        root.setProperty ("record", s->record.id, nullptr);
    root.setProperty ("chopMode", (int) chopMode, nullptr);
    root.setProperty ("numSlices", numSlices, nullptr);
    juce::String mutes, solos;
    for (int i = 0; i < StemSplitter::numStems; ++i)
    {
        mutes << (stemMute[(size_t) i] ? "1" : "0");
        solos << (stemSolo[(size_t) i] ? "1" : "0");
    }
    root.setProperty ("stemMute", mutes, nullptr);
    root.setProperty ("stemSolo", solos, nullptr);
    juce::ValueTree pads ("Pads");
    for (int i = 0; i < activePads.load(); ++i)
    {
        juce::ValueTree p ("Pad");
        p.setProperty ("start", (juce::int64) padStart[(size_t) i].load(), nullptr);
        p.setProperty ("end", (juce::int64) padEnd[(size_t) i].load(), nullptr);
        pads.appendChild (p, nullptr);
    }
    root.appendChild (pads, nullptr);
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
    chopMode = (ChopMode) juce::jlimit (0, 2, (int) root.getProperty ("chopMode", 0));
    numSlices = juce::jlimit (1, numPads, (int) root.getProperty ("numSlices", 8));
    auto mutes = root.getProperty ("stemMute", "0000").toString(), solos = root.getProperty ("stemSolo", "0000").toString();
    for (int i = 0; i < StemSplitter::numStems; ++i)
    {
        stemMute[(size_t) i] = mutes[i] == '1';
        stemSolo[(size_t) i] = solos[i] == '1';
    }
    updateStemGains();

    std::vector<Slice> slices;
    for (auto pad : root.getChildWithName ("Pads"))
        slices.push_back ({ (juce::int64) pad.getProperty ("start"), (juce::int64) pad.getProperty ("end") });

    auto id = root.getProperty ("record").toString();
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
    currentIndex = idx;
    startLoad (r, slices); // empty slices -> fresh chop

}

juce::AudioProcessorEditor* SliceCrateProcessor::createEditor()
{
    return new SliceCrateEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SliceCrateProcessor();
}
