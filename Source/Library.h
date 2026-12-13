#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_data_structures/juce_data_structures.h>
#include "Chopper.h"

// One "record" in the crate: either a built-in (embedded) track or an audio
// file from the user's library folder.
struct Record
{
    juce::String id;        // "builtin:record_01.ogg" or an absolute file path
    juce::String title, artist, genre, key;
    double bpm = 0.0;       // 0 = unknown, estimate on load
    bool builtIn = false;
    bool drums = false;     // a drum break (goes to the DRUMS deck)

    juce::File getFile() const { return builtIn ? juce::File() : juce::File (id); }
};

// Decoded audio, ready for the audio thread. Immutable once created.
struct SampleData : public juce::ReferenceCountedObject
{
    using Ptr = juce::ReferenceCountedObjectPtr<SampleData>;

    Record record;
    juce::AudioBuffer<float> audio; // always stereo
    double sampleRate = 44100.0;
    double bpm = 90.0;              // known or estimated
    juce::int64 firstBeat = 0;      // sample index of the first downbeat
    juce::Array<float> peaks;       // overview for drawing: |max| per bin
    OnsetEnvelope onsets;           // used by the transient chopper
    std::vector<juce::AudioBuffer<float>> stems; // empty, or vox/drums/bass/music (same length as audio)
    bool hasStems() const { return stems.size() == 4; }
    static constexpr int numPeakBins = 2048;
};

class Library
{
public:
    Library();
    ~Library();

    // Built-ins are available immediately; the user folder is scanned on a background
    // thread (a huge folder must never freeze the host). onChanged fires when it's done.
    void rescanUserFolder();
    std::function<void()> onChanged;
    static constexpr int maxUserFiles = 5000;
    const juce::Array<Record>& getRecords() const { return records; }
    juce::StringArray getGenres() const;

    int indexOf (const juce::String& id) const;
    // Pick a random record, optionally filtered by genre ("" = any) and kind
    // (drums: 1 = only breaks, 0 = only music, -1 = either), avoiding `current`.
    int randomIndex (const juce::String& genre, int current, juce::Random& rng, int drums = -1) const;
    // Next/previous record of the same kind
    int stepIndex (int current, int delta, int drums) const;

    juce::File getUserFolder() const { return userFolder; }
    void setUserFolder (const juce::File& f);

    // Decodes and analyses a record. Safe to call from a background thread.
    static SampleData::Ptr load (const Record& r, juce::AudioFormatManager& fm);
    static Record recordForFile (const juce::File& f);

    static juce::String audioWildcard() { return "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3"; }
    static bool isAudioFile (const juce::File& f) { return f.hasFileExtension ("wav;aif;aiff;flac;ogg;mp3"); }

    // Copies a dropped/opened file into the crate (<library>/Dropped) unless it's already
    // inside the library folder. Returns the file to load.
    juce::File addToCrate (const juce::File& f);

private:
    void rebuild();

    juce::Array<Record> builtIns, userRecords, records;
    juce::File userFolder;
    std::unique_ptr<juce::PropertiesFile> settings;
    juce::ThreadPool scanner { 1 };
    std::atomic<int> scanGeneration { 0 };

    JUCE_DECLARE_WEAK_REFERENCEABLE (Library)
};
