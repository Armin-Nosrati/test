#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_data_structures/juce_data_structures.h>
#include "Core.h"
#include <atomic>
#include <functional>
#include <memory>
#include <vector>

namespace refmatch
{
// Analyses an audio file (whole file) into a long-term band spectrum + loudness.
bool analyseFile (const juce::File& file, BandResult& out, juce::String& error,
                  const std::function<void (float)>& progress,
                  const std::function<bool()>& shouldCancel);

// Holds the reference tracks. Thread-safe; analysis runs on a background thread.
class ReferenceLibrary
{
public:
    enum class Status { Analysing, Ready, Failed };

    struct Entry
    {
        int id = 0;
        juce::String name, path, error;
        bool enabled = true;
        Status status = Status::Analysing;
        float progress = 0.0f;
        BandResult result;
    };

    ReferenceLibrary();
    ~ReferenceLibrary();

    void addFiles (const juce::Array<juce::File>& files);
    void removeEntry (int id);
    void clear();
    void setEnabled (int id, bool shouldBeEnabled);

    std::vector<Entry> getEntries() const;
    TargetCurve buildTarget (Anchor anchor) const;
    int getVersion() const noexcept { return version.load(); }

    juce::ValueTree toValueTree() const;
    void fromValueTree (const juce::ValueTree& tree);

private:
    class Job;
    void setProgress (int id, float p);
    void finishEntry (int id, bool ok, const BandResult& r, const juce::String& err);

    static constexpr int kMaxEntries = 16;

    mutable juce::CriticalSection lock;
    std::vector<Entry> entries;
    int nextId = 1;
    std::atomic<int> version { 0 };
    std::unique_ptr<juce::ThreadPool> pool;
};
} // namespace refmatch
