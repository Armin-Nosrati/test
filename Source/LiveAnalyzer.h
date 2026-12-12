#pragma once

#include "Core.h"
#include <atomic>
#include <vector>

namespace refmatch
{
// Receives audio from the audio thread through a lock-free FIFO and analyses it on a
// background thread, so the audio callback never does FFT work.
class LiveAnalyzer : private juce::Thread
{
public:
    LiveAnalyzer();
    ~LiveAnalyzer() override;

    void prepare (double sampleRate);
    void pushBlock (const float* const* channels, int numChannels, int numSamples) noexcept; // audio thread
    void requestReset() noexcept { resetFlag = true; }
    void setAverageSeconds (double s) noexcept { averageSeconds = s; }   // 0 = whole song
    BandResult getSnapshot() const;

private:
    void run() override;
    void publish (const BandAnalyzerCore& core);

    static constexpr int kFifoSize = 1 << 17;
    juce::AbstractFifo fifo { kFifoSize };
    std::array<std::vector<float>, 2> storage;
    std::atomic<int> numChannels { 2 };
    std::atomic<double> sampleRate { 0.0 };
    std::atomic<double> averageSeconds { 30.0 };
    std::atomic<bool> resetFlag { false };

    mutable juce::SpinLock snapLock;
    BandResult snapshot;
};
} // namespace refmatch
