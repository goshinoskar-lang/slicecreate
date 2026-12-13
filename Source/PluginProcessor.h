#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include "Library.h"
#include "StemSplitter.h"

class SliceCrateProcessor : public juce::AudioProcessor,
                            public juce::ChangeBroadcaster
{
public:
    static constexpr int numPads = 16;
    static constexpr int baseNote = 36; // C1 in Ableton = pad 1
    static constexpr int maxVoices = 16;

    SliceCrateProcessor();
    ~SliceCrateProcessor() override;

    // --- AudioProcessor
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "SliceCrate"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // --- Message-thread API used by the editor
    Library& getLibrary() { return library; }
    void loadRecord (int libraryIndex);
    void loadFile (const juce::File& file);
    void digRandom (const juce::String& genre);
    void stepRecord (int delta);
    void goBack();                       // previous record you were on, with its chops
    bool canGoBack() const { return ! history.empty(); }
    bool isLoading() const { return loading.load(); }

    SampleData::Ptr getSample() const;
    Chopper::Context getChopContext() const;

    ChopMode getChopMode() const { return chopMode; }
    void setChopMode (ChopMode m);
    int getNumSlices() const { return numSlices; }
    void setNumSlices (int n);
    void rechop();

    int getNumActivePads() const { return activePads.load(); }
    Slice getPad (int pad) const;
    void setPad (int pad, Slice s); // clamps to the record
    void scalePad (int pad, double factor);
    void nudgePad (int pad, int beats);

    void playPadFromUI (int pad, bool down);
    float getPadPlayhead (int pad) const { return padPlayhead[(size_t) pad].load(); } // sample pos or -1

    juce::File exportPad (int pad); // writes a WAV (with the current stem mix) and returns it

    // --- Stems (Windows only, see StemSplitter)
    void splitStems();
    bool isSplitting() const { return splitting.load(); }
    float getSplitProgress() const { return splitProgress.load(); }
    juce::String getSplitStatus() const;
    void setStemMute (int stem, bool m);
    void setStemSolo (int stem, bool s);
    bool getStemMute (int stem) const { return stemMute[(size_t) stem]; }
    bool getStemSolo (int stem) const { return stemSolo[(size_t) stem]; }
    static juce::File getExportFolder();

    juce::AudioProcessorValueTreeState params;

private:
    struct Voice
    {
        bool active = false, held = false, releasing = false;
        int pad = -1, note = -1;
        double pos = 0.0;
        float velocity = 1.0f, env = 0.0f;
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void setSample (SampleData::Ptr s, const std::vector<Slice>* restoredSlices);
    void applySlices (const std::vector<Slice>& slices);
    void startLoad (const Record& r, std::vector<Slice> restoredSlices);
    void pushHistory();

    struct HistoryEntry
    {
        Record record;
        std::vector<Slice> slices;
        ChopMode mode;
        int numSlices;
        int index;
    };
    std::vector<HistoryEntry> history;
    void handleNoteOn (int note, float velocity);
    void handleNoteOff (int note);
    void updateStemGains();
    void setStatus (const juce::String& s);
    void renderVoices (juce::AudioBuffer<float>& out, int start, int num, const SampleData& s, double rate);

    Library library;
    juce::AudioFormatManager bgFormatManager; // only used on the loader thread
    juce::ThreadPool loader { 1 };
    std::atomic<int> loadGeneration { 0 };
    std::atomic<bool> loading { false };

    juce::SpinLock sampleLock;          // guards `sample` (audio thread only try-locks)
    SampleData::Ptr sample;             // what the audio thread plays
    SampleData::Ptr uiSample;           // same object, message-thread copy
    std::atomic<bool> resetVoices { false };

    std::array<std::atomic<juce::int64>, numPads> padStart {}, padEnd {};
    std::array<std::atomic<float>, numPads> padPlayhead {};
    std::atomic<int> activePads { 0 };

    ChopMode chopMode = ChopMode::Phrases;
    int numSlices = 8;
    juce::Random rng;
    int currentIndex = -1;

    std::array<std::atomic<float>, StemSplitter::numStems> stemGains;
    std::array<bool, StemSplitter::numStems> stemMute {}, stemSolo {};
    juce::ThreadPool splitterPool { 1 };
    std::atomic<bool> splitting { false };
    std::atomic<float> splitProgress { 0.0f };
    juce::CriticalSection statusLock;
    juce::String splitStatus;

    juce::MidiKeyboardState uiKeyboard; // UI pad clicks are injected as MIDI
    std::array<Voice, maxVoices> voices;
    double hostRate = 44100.0;

    std::atomic<float>* pitchParam = nullptr;
    std::atomic<float>* gainParam = nullptr;
    std::atomic<float>* modeParam = nullptr;
    std::atomic<float>* gateParam = nullptr;
    std::atomic<float>* chokeParam = nullptr;
    std::atomic<float>* syncParam = nullptr;

    JUCE_DECLARE_WEAK_REFERENCEABLE (SliceCrateProcessor)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SliceCrateProcessor)
};
