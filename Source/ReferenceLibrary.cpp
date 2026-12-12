#include "ReferenceLibrary.h"

namespace refmatch
{
bool analyseFile (const juce::File& file, BandResult& out, juce::String& error,
                  const std::function<void (float)>& progress,
                  const std::function<bool()>& shouldCancel)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));
    if (reader == nullptr || reader->sampleRate <= 0.0 || reader->numChannels == 0)
    {
        error = "Unsupported or unreadable file";
        return false;
    }

    const int nCh = (int) std::min (2u, reader->numChannels);
    BandAnalyzerCore core;
    core.prepare (reader->sampleRate, 0.0);

    constexpr int block = 1 << 16;
    juce::AudioBuffer<float> buffer (nCh, block);
    const juce::int64 total = reader->lengthInSamples;

    for (juce::int64 pos = 0; pos < total; pos += block)
    {
        if (shouldCancel && shouldCancel()) { error = "Cancelled"; return false; }
        const int n = (int) std::min<juce::int64> (block, total - pos);
        buffer.clear();
        if (! reader->read (&buffer, 0, n, pos, true, nCh > 1))
        {
            error = "Read error";
            return false;
        }
        core.push (buffer.getArrayOfReadPointers(), nCh, n);
        if (progress) progress ((float) pos / (float) std::max<juce::int64> (1, total));
    }

    out = core.getResult();
    if (out.frames < 2)
    {
        error = "Too short or silent (need > 2 s of audio)";
        return false;
    }
    return true;
}

//==============================================================================
class ReferenceLibrary::Job : public juce::ThreadPoolJob
{
public:
    Job (ReferenceLibrary& o, int i, juce::File f)
        : juce::ThreadPoolJob ("RefMatch analysis"), owner (o), id (i), file (std::move (f)) {}

    JobStatus runJob() override
    {
        BandResult r;
        juce::String err;
        const bool ok = analyseFile (file, r, err,
                                     [this] (float p) { owner.setProgress (id, p); },
                                     [this] { return shouldExit(); });
        owner.finishEntry (id, ok, r, err);
        return jobHasFinished;
    }

private:
    ReferenceLibrary& owner;
    int id;
    juce::File file;
};

ReferenceLibrary::ReferenceLibrary() = default;

ReferenceLibrary::~ReferenceLibrary()
{
    if (pool != nullptr) pool->removeAllJobs (true, 10000);
}

void ReferenceLibrary::addFiles (const juce::Array<juce::File>& files)
{
    for (const auto& f : files)
    {
        int id = 0;
        {
            const juce::ScopedLock sl (lock);
            if ((int) entries.size() >= kMaxEntries) break;
            bool dup = false;
            for (const auto& e : entries) dup = dup || e.path == f.getFullPathName();
            if (dup || ! f.existsAsFile()) continue;

            Entry e;
            e.id = id = nextId++;
            e.name = f.getFileNameWithoutExtension();
            e.path = f.getFullPathName();
            entries.push_back (std::move (e));
        }
        if (pool == nullptr) pool = std::make_unique<juce::ThreadPool> (1);
        pool->addJob (new Job (*this, id, f), true);
        ++version;
    }
}

void ReferenceLibrary::removeEntry (int id)
{
    {
        const juce::ScopedLock sl (lock);
        entries.erase (std::remove_if (entries.begin(), entries.end(),
                                       [id] (const Entry& e) { return e.id == id; }), entries.end());
    }
    ++version;
}

void ReferenceLibrary::clear()
{
    {
        const juce::ScopedLock sl (lock);
        entries.clear();
    }
    ++version;
}

void ReferenceLibrary::setEnabled (int id, bool shouldBeEnabled)
{
    {
        const juce::ScopedLock sl (lock);
        for (auto& e : entries) if (e.id == id) e.enabled = shouldBeEnabled;
    }
    ++version;
}

std::vector<ReferenceLibrary::Entry> ReferenceLibrary::getEntries() const
{
    const juce::ScopedLock sl (lock);
    return entries;
}

TargetCurve ReferenceLibrary::buildTarget (Anchor anchor) const
{
    std::vector<BandResult> refs;
    {
        const juce::ScopedLock sl (lock);
        for (const auto& e : entries)
            if (e.enabled && e.status == Status::Ready) refs.push_back (e.result);
    }
    return refmatch::buildTarget (refs, anchor);
}

void ReferenceLibrary::setProgress (int id, float p)
{
    {
        const juce::ScopedLock sl (lock);
        for (auto& e : entries)
            if (e.id == id)
            {
                if (p - e.progress < 0.03f) return;
                e.progress = p;
            }
    }
    ++version;
}

void ReferenceLibrary::finishEntry (int id, bool ok, const BandResult& r, const juce::String& err)
{
    {
        const juce::ScopedLock sl (lock);
        for (auto& e : entries)
            if (e.id == id)
            {
                e.status = ok ? Status::Ready : Status::Failed;
                e.progress = 1.0f;
                e.error = err;
                if (ok) e.result = r;
            }
    }
    ++version;
}

//==============================================================================
juce::ValueTree ReferenceLibrary::toValueTree() const
{
    juce::ValueTree tree ("REFERENCES");
    const juce::ScopedLock sl (lock);
    for (const auto& e : entries)
    {
        if (e.status != Status::Ready) continue;
        juce::ValueTree v ("REF");
        v.setProperty ("name", e.name, nullptr);
        v.setProperty ("path", e.path, nullptr);
        v.setProperty ("enabled", e.enabled, nullptr);
        v.setProperty ("total", e.result.totalDb, nullptr);
        v.setProperty ("lufs", e.result.lufs, nullptr);
        v.setProperty ("frames", e.result.frames, nullptr);
        v.setProperty ("seconds", e.result.seconds, nullptr);
        v.setProperty ("sr", e.result.sampleRate, nullptr);

        juce::StringArray bands;
        int mask = 0;
        for (size_t b = 0; b < (size_t) kNumBands; ++b)
        {
            bands.add (juce::String (e.result.bandDb[b], 3));
            if (e.result.valid[b]) mask |= (1 << b);
        }
        v.setProperty ("mask", mask, nullptr);
        v.setProperty ("bands", bands.joinIntoString (","), nullptr);
        tree.appendChild (v, nullptr);
    }
    return tree;
}

void ReferenceLibrary::fromValueTree (const juce::ValueTree& tree)
{
    std::vector<Entry> loaded;
    int idCounter;
    { const juce::ScopedLock sl (lock); idCounter = nextId; }
    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto v = tree.getChild (i);
        if (! v.hasType ("REF")) continue;
        const auto bands = juce::StringArray::fromTokens (v["bands"].toString(), ",", "");
        if (bands.size() != kNumBands) continue;

        Entry e;
        e.id = idCounter++;
        e.name = v["name"].toString();
        e.path = v["path"].toString();
        e.enabled = (bool) v["enabled"];
        e.status = Status::Ready;
        e.progress = 1.0f;
        e.result.totalDb = (float) (double) v["total"];
        e.result.lufs = (float) (double) v["lufs"];
        e.result.frames = (int) v["frames"];
        e.result.seconds = (double) v["seconds"];
        e.result.sampleRate = (double) v["sr"];
        const int mask = (int) v["mask"];
        for (size_t b = 0; b < (size_t) kNumBands; ++b)
        {
            e.result.bandDb[b] = bands[(int) b].getFloatValue();
            e.result.valid[b] = (mask & (1 << b)) != 0;
        }
        loaded.push_back (std::move (e));
    }

    {
        const juce::ScopedLock sl (lock);
        // keep anything still being analysed
        for (auto& e : entries)
            if (e.status == Status::Analysing) loaded.push_back (e);
        entries = std::move (loaded);
        nextId = idCounter;
    }
    ++version;
}
} // namespace refmatch
