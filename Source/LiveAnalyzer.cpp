#include "LiveAnalyzer.h"

namespace refmatch
{
LiveAnalyzer::LiveAnalyzer() : juce::Thread ("RefMatch live analysis")
{
    for (auto& s : storage) s.assign ((size_t) kFifoSize, 0.0f);
}

LiveAnalyzer::~LiveAnalyzer()
{
    stopThread (3000);
}

void LiveAnalyzer::prepare (double sr)
{
    sampleRate = sr;
    if (! isThreadRunning()) startThread (Priority::low);
}

void LiveAnalyzer::pushBlock (const float* const* channels, int nCh, int n) noexcept
{
    if (n <= 0 || nCh <= 0 || fifo.getFreeSpace() < n) return;   // drop if the analyser fell behind
    nCh = std::min (nCh, 2);
    numChannels = nCh;

    int s1, z1, s2, z2;
    fifo.prepareToWrite (n, s1, z1, s2, z2);
    for (int ch = 0; ch < nCh; ++ch)
    {
        if (z1 > 0) std::memcpy (storage[(size_t) ch].data() + s1, channels[ch], sizeof (float) * (size_t) z1);
        if (z2 > 0) std::memcpy (storage[(size_t) ch].data() + s2, channels[ch] + z1, sizeof (float) * (size_t) z2);
    }
    fifo.finishedWrite (z1 + z2);
}

BandResult LiveAnalyzer::getSnapshot() const
{
    const juce::SpinLock::ScopedLockType sl (snapLock);
    return snapshot;
}

void LiveAnalyzer::publish (const BandAnalyzerCore& core)
{
    auto r = core.getResult();
    const juce::SpinLock::ScopedLockType sl (snapLock);
    snapshot = std::move (r);
}

void LiveAnalyzer::run()
{
    BandAnalyzerCore core;
    double coreSr = 0.0, coreTau = -1.0;
    std::array<std::vector<float>, 2> tmp;
    for (auto& t : tmp) t.assign ((size_t) kHop, 0.0f);

    while (! threadShouldExit())
    {
        const double sr = sampleRate.load();
        const double tau = averageSeconds.load();
        if (sr > 0.0 && sr != coreSr)
        {
            core.prepare (sr, tau);
            coreSr = sr; coreTau = tau;
            publish (core);
        }
        else if (tau != coreTau)
        {
            core.setForgetSeconds (tau);
            coreTau = tau;
        }
        if (resetFlag.exchange (false))
        {
            core.reset();
            publish (core);
        }

        bool any = false;
        while (coreSr > 0.0 && fifo.getNumReady() >= kHop && ! threadShouldExit())
        {
            int s1, z1, s2, z2;
            fifo.prepareToRead (kHop, s1, z1, s2, z2);
            const int nCh = juce::jlimit (1, 2, numChannels.load());
            for (int ch = 0; ch < nCh; ++ch)
            {
                if (z1 > 0) std::memcpy (tmp[(size_t) ch].data(), storage[(size_t) ch].data() + s1, sizeof (float) * (size_t) z1);
                if (z2 > 0) std::memcpy (tmp[(size_t) ch].data() + z1, storage[(size_t) ch].data() + s2, sizeof (float) * (size_t) z2);
            }
            fifo.finishedRead (z1 + z2);
            const float* ptrs[2] = { tmp[0].data(), tmp[1].data() };
            core.push (ptrs, nCh, kHop);
            any = true;
        }
        if (any) publish (core);
        wait (any ? 5 : 25);
    }
}
} // namespace refmatch
