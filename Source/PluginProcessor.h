#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include "Library.h"
#include "StemSplitter.h"

// Two decks play at once:
//   SAMPLE deck: the record you're chopping  -> MIDI C1..D#2 (36..51)
//   DRUMS deck:  a break (or any record's drums) -> MIDI E2..G3 (52..67)
// The drums deck can lock to the sample's tempo, and LINK starts the selected drum
// loop whenever you play a sample pad, so chops and drums run together.
class SliceCrateProcessor : public juce::AudioProcessor,
                            public juce::ChangeBroadcaster
{
public:
    static constexpr int numPads = 16;
    static constexpr int numDecks = 2;
    static constexpr int sampleDeck = 0, drumDeck = 1;
    static constexpr int baseNote = 36; // C1 in Ableton = sample pad 1
    static constexpr int maxVoices = 24;
    static int baseNoteFor (int deck) { return baseNote + deck * numPads; }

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

    // --- Message-thread API. Everything below acts on the deck being edited in the UI.
    int getEditDeck() const { return editDeck; }
    void setEditDeck (int d);

    Library& getLibrary() { return library; }
    void loadRecord (int libraryIndex);
    void loadFile (const juce::File& file);
    void digRandom (const juce::String& genre);
    void stepRecord (int delta);
    void goBack();                       // previous record this deck was on, with its chops
    bool canGoBack() const { return ! deck().history.empty(); }
    bool isLoading() const { return deck().loading.load(); }

    SampleData::Ptr getSample() const { return deck().uiSample; }
    SampleData::Ptr getSampleOf (int d) const { return decks[(size_t) d].uiSample; }
    Chopper::Context getChopContext() const;

    ChopMode getChopMode() const { return deck().chopMode; }
    void setChopMode (ChopMode m);
    int getNumSlices() const { return deck().numSlices; }
    void setNumSlices (int n);
    void rechop();

    int getNumActivePads() const { return deck().activePads.load(); }
    Slice getPad (int pad) const;
    void setPad (int pad, Slice s); // clamps to the record
    void scalePad (int pad, double factor);
    void nudgePad (int pad, int beats);

    void playPadFromUI (int pad, bool down);
    float getPadPlayhead (int pad) const { return deck().padPlayhead[(size_t) pad].load(); } // sample pos or -1
    bool isDeckPlaying (int d) const;

    // Drum pad that LINK triggers along with sample pads
    int getLinkPad() const { return linkPad.load(); }
    void setLinkPad (int p) { linkPad = juce::jlimit (0, numPads - 1, p); sendChangeMessage(); }

    // Writes a WAV of the pad (with the current stem mix). On the sample deck with LINK on,
    // the linked drum loop is mixed in, tempo-matched.
    juce::File exportPad (int pad);
    static juce::File getExportFolder();

    // --- Stems (Windows only, see StemSplitter)
    void splitStems();
    bool isSplitting() const { return splitting.load(); }
    float getSplitProgress() const { return splitProgress.load(); }
    juce::String getSplitStatus() const;
    void setStemMute (int stem, bool m);
    void setStemSolo (int stem, bool s);
    bool getStemMute (int stem) const { return deck().stemMute[(size_t) stem]; }
    bool getStemSolo (int stem) const { return deck().stemSolo[(size_t) stem]; }

    juce::AudioProcessorValueTreeState params;

private:
    struct HistoryEntry
    {
        Record record;
        std::vector<Slice> slices;
        ChopMode mode;
        int numSlices;
        int index;
    };

    struct Deck
    {
        SampleData::Ptr sample;   // what the audio thread plays (guarded by sampleLock)
        SampleData::Ptr uiSample; // same object, message-thread copy
        std::atomic<bool> resetVoices { false };
        std::array<std::atomic<juce::int64>, numPads> padStart {}, padEnd {};
        std::array<std::atomic<float>, numPads> padPlayhead {};
        std::atomic<int> activePads { 0 };
        std::array<std::atomic<float>, StemSplitter::numStems> stemGains;
        std::array<bool, StemSplitter::numStems> stemMute {}, stemSolo {};
        ChopMode chopMode = ChopMode::Phrases;
        int numSlices = 8;
        int currentIndex = -1;
        std::vector<HistoryEntry> history;
        std::atomic<int> loadGeneration { 0 };
        std::atomic<bool> loading { false };
    };

    struct Voice
    {
        bool active = false, held = false, releasing = false, linked = false;
        int deck = 0, pad = -1, note = -1;
        double pos = 0.0;
        float velocity = 1.0f, env = 0.0f;
    };

    Deck& deck() { return decks[(size_t) editDeck]; }
    const Deck& deck() const { return decks[(size_t) editDeck]; }

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void setSample (int d, SampleData::Ptr s, const std::vector<Slice>* restoredSlices);
    void applySlices (int d, const std::vector<Slice>& slices);
    void rechopDeck (int d);
    void startLoad (int d, const Record& r, std::vector<Slice> restoredSlices);
    void loadIndexInto (int d, int libraryIndex);
    void pushHistory (int d);
    void updateStemGains (int d);
    void setStatus (const juce::String& s);
    juce::ValueTree deckState (int d) const;
    void restoreDeck (int d, const juce::ValueTree& t);
    double drumTargetBpm (bool includePitch) const;

    void handleNoteOn (int note, float velocity);
    void handleNoteOff (int note);
    void startVoice (int d, int pad, int note, float velocity, bool linked);
    void renderVoices (juce::AudioBuffer<float>& out, int start, int num, const std::array<double, numDecks>& rates);
    bool deckLoops (int d) const;
    bool deckGates (int d) const;

    Library library;
    juce::AudioFormatManager bgFormatManager; // only used on loader/splitter threads
    juce::ThreadPool loader { 1 };

    juce::SpinLock sampleLock; // guards each deck's `sample` (audio thread only try-locks)
    std::array<Deck, numDecks> decks;
    int editDeck = sampleDeck;
    std::atomic<int> linkPad { 0 };
    juce::Random rng;

    juce::ThreadPool splitterPool { 1 };
    std::atomic<bool> splitting { false };
    std::atomic<float> splitProgress { 0.0f };
    juce::CriticalSection statusLock;
    juce::String splitStatus;

    juce::MidiKeyboardState uiKeyboard; // UI pad clicks are injected as MIDI
    std::array<Voice, maxVoices> voices;
    int heldSampleNotes = 0;            // audio thread only: drives LINK
    double hostRate = 44100.0;

    std::atomic<float>* pitchParam = nullptr;
    std::atomic<float>* gainParam = nullptr;
    std::atomic<float>* modeParam = nullptr;
    std::atomic<float>* gateParam = nullptr;
    std::atomic<float>* chokeParam = nullptr;
    std::atomic<float>* syncParam = nullptr;
    std::atomic<float>* drumGainParam = nullptr;
    std::atomic<float>* drumModeParam = nullptr;
    std::atomic<float>* lockParam = nullptr;
    std::atomic<float>* linkParam = nullptr;

    JUCE_DECLARE_WEAK_REFERENCEABLE (SliceCrateProcessor)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SliceCrateProcessor)
};
