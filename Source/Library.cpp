#include "Library.h"
#include "Chopper.h"
#include "StemSplitter.h"
#include "BinaryData.h"

namespace
{
juce::PropertiesFile::Options settingsOptions()
{
    juce::PropertiesFile::Options o;
    o.applicationName = "SliceCrate";
    o.filenameSuffix = ".settings";
    o.folderName = "SliceCrate";
    o.osxLibrarySubFolder = "Application Support";
    return o;
}

juce::String resourceNameFor (const juce::String& fileName)
{
    // juce_add_binary_data turns "record_01.ogg" into "record_01_ogg"
    return fileName.replaceCharacter ('.', '_').replaceCharacter ('-', '_');
}
} // namespace

Library::Library()
{
    settings = std::make_unique<juce::PropertiesFile> (settingsOptions());
    auto defaultFolder = juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("SliceCrate");
    userFolder = juce::File (settings->getValue ("userFolder", defaultFolder.getFullPathName()));
    if (! userFolder.exists())
        userFolder.createDirectory();
    rescanUserFolder();
}

void Library::setUserFolder (const juce::File& f)
{
    userFolder = f;
    settings->setValue ("userFolder", f.getFullPathName());
    settings->saveIfNeeded();
    rescanUserFolder();
}

Library::~Library()
{
    scanner.removeAllJobs (true, 3000);
}

void Library::rebuild()
{
    records = builtIns;
    records.addArray (userRecords);
}

void Library::rescanUserFolder()
{
    builtIns.clear();

    // Built-in records, described by the embedded records.json
    int size = 0;
    if (auto* json = SliceCrateData::getNamedResource ("records_json", size))
    {
        auto parsed = juce::JSON::parse (juce::String::fromUTF8 (json, size));
        if (auto* arr = parsed.getArray())
        {
            for (auto& v : *arr)
            {
                Record r;
                r.builtIn = true;
                r.id = "builtin:" + v["file"].toString();
                r.title = v["title"].toString();
                r.artist = v["artist"].toString();
                r.genre = v["genre"].toString();
                r.key = v["key"].toString();
                r.bpm = (double) v["bpm"];
                r.drums = v["kind"].toString() == "drums";
                builtIns.add (r);
            }
        }
    }

    rebuild();

    // User library: audio files under the folder (recursive), scanned in the background
    const int gen = ++scanGeneration;
    const auto folder = userFolder;
    juce::WeakReference<Library> weak (this);
    scanner.removeAllJobs (true, 2000);
    scanner.addJob ([weak, folder, gen]
    {
        juce::Array<Record> found;
        if (folder.isDirectory())
        {
            auto* job = juce::ThreadPoolJob::getCurrentThreadPoolJob();
            for (const auto& entry : juce::RangedDirectoryIterator (folder, true, audioWildcard(),
                                                                     juce::File::findFiles | juce::File::ignoreHiddenFiles))
            {
                if ((job != nullptr && job->shouldExit()) || found.size() >= maxUserFiles)
                    break;
                found.add (recordForFile (entry.getFile()));
            }
        }
        juce::MessageManager::callAsync ([weak, found, gen]
        {
            auto* self = weak.get();
            if (self == nullptr || gen != self->scanGeneration.load())
                return;
            // Keep anything added (e.g. dropped) while the scan ran
            juce::Array<Record> merged = found;
            for (auto& r : self->userRecords)
                if (std::none_of (merged.begin(), merged.end(), [&] (const Record& m) { return m.id == r.id; }))
                    merged.add (r);
            self->userRecords = merged;
            self->rebuild();
            if (self->onChanged)
                self->onChanged();
        });
    });
}

juce::File Library::addToCrate (const juce::File& f)
{
    if (f.isAChildOf (userFolder))
    {
        if (indexOf (f.getFullPathName()) < 0)
        {
            userRecords.add (recordForFile (f));
            rebuild();
        }
        return f;
    }
    auto dest = userFolder.getChildFile ("Dropped").getChildFile (f.getFileName());
    dest.getParentDirectory().createDirectory();
    if (! dest.existsAsFile() || dest.getSize() != f.getSize())
        if (! f.copyFileTo (dest))
            return f; // couldn't copy: just play it from where it is
    if (indexOf (dest.getFullPathName()) < 0)
    {
        userRecords.add (recordForFile (dest));
        rebuild();
    }
    return dest;
}

Record Library::recordForFile (const juce::File& f)
{
    Record r;
    r.id = f.getFullPathName();
    r.title = f.getFileNameWithoutExtension();
    r.artist = f.getParentDirectory().getFileName();
    r.genre = "My Library";
    return r;
}

juce::StringArray Library::getGenres() const
{
    juce::StringArray g;
    for (auto& r : records)
        g.addIfNotAlreadyThere (r.genre);
    return g;
}

int Library::indexOf (const juce::String& id) const
{
    for (int i = 0; i < records.size(); ++i)
        if (records.getReference (i).id == id)
            return i;
    return -1;
}

int Library::stepIndex (int current, int delta, int drums) const
{
    const int n = records.size();
    if (n == 0)
        return -1;
    int i = current < 0 ? (delta > 0 ? -1 : 0) : current;
    for (int tries = 0; tries < n; ++tries)
    {
        i = (i + delta + n) % n;
        if (drums < 0 || records.getReference (i).drums == (drums == 1))
            return i;
    }
    return current;
}

int Library::randomIndex (const juce::String& genre, int current, juce::Random& rng, int drums) const
{
    juce::Array<int> candidates;
    for (int i = 0; i < records.size(); ++i)
    {
        const auto& r = records.getReference (i);
        if ((genre.isEmpty() || r.genre == genre) && i != current && (drums < 0 || r.drums == (drums == 1)))
            candidates.add (i);
    }
    if (candidates.isEmpty())
        return current;
    return candidates[rng.nextInt (candidates.size())];
}

SampleData::Ptr Library::load (const Record& r, juce::AudioFormatManager& fm)
{
    std::unique_ptr<juce::AudioFormatReader> reader;

    if (r.builtIn)
    {
        int size = 0;
        auto name = resourceNameFor (r.id.fromFirstOccurrenceOf ("builtin:", false, false));
        if (auto* data = SliceCrateData::getNamedResource (name.toRawUTF8(), size))
            reader.reset (fm.createReaderFor (std::make_unique<juce::MemoryInputStream> (data, (size_t) size, false)));
    }
    else
    {
        reader.reset (fm.createReaderFor (r.getFile()));
    }

    if (reader == nullptr || reader->lengthInSamples <= 0)
        return nullptr;

    // Cap at 10 minutes so a stray podcast doesn't eat all the RAM
    auto maxLen = (juce::int64) (reader->sampleRate * 600.0);
    auto len = (int) juce::jmin (reader->lengthInSamples, maxLen);

    SampleData::Ptr s = new SampleData();
    s->record = r;
    s->sampleRate = reader->sampleRate;
    s->audio.setSize (2, len);
    reader->read (&s->audio, 0, len, 0, true, true);
    if (reader->numChannels == 1)
        s->audio.copyFrom (1, 0, s->audio, 0, 0, len);

    // Waveform overview
    s->peaks.resize (SampleData::numPeakBins);
    for (int b = 0; b < SampleData::numPeakBins; ++b)
    {
        auto start = (int) ((juce::int64) b * len / SampleData::numPeakBins);
        auto end = juce::jmax (start + 1, (int) ((juce::int64) (b + 1) * len / SampleData::numPeakBins));
        end = juce::jmin (end, len);
        float m = 0.0f;
        for (int ch = 0; ch < 2; ++ch)
            m = juce::jmax (m, s->audio.getMagnitude (ch, start, end - start));
        s->peaks.set (b, m);
    }
    auto maxPeak = juce::jmax (0.001f, juce::FloatVectorOperations::findMaximum (s->peaks.getRawDataPointer(), s->peaks.size()));
    for (auto& p : s->peaks)
        p /= maxPeak;

    // Tempo + beat grid
    s->onsets = Chopper::onsetEnvelope (s->audio, s->sampleRate);
    s->bpm = r.bpm > 0 ? r.bpm : Chopper::estimateTempo (s->onsets);
    // Built-in records start right on a downbeat; for anything else, find the grid
    s->firstBeat = r.builtIn ? 0 : Chopper::findFirstBeat (s->onsets, s->bpm, s->sampleRate);
    if (s->record.bpm <= 0)
        s->record.bpm = s->bpm;

    // Stems split earlier come back instantly
    if (StemSplitter::isEnabled())
        StemSplitter::loadCached (*s, fm);
    return s;
}
