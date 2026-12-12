#pragma once

#include <juce_core/juce_core.h>
#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

// Pure DSP / comparison logic. No GUI code here, so it can be unit-tested headless.
namespace refmatch
{
constexpr int kNumBands = 31;            // 1/3-octave bands, ~20 Hz ... ~20 kHz
constexpr int kFftOrder = 15;
constexpr int kFftSize  = 1 << kFftOrder;
constexpr int kHop      = kFftSize / 4;
constexpr int kMidFirstBand = 12;        // 315 Hz
constexpr int kMidLastBand  = 22;        // ~3.2 kHz
constexpr float kFloorDb = -140.0f;
constexpr double kGatePower = 1.0e-7;    // -70 dBFS mean-square: frames below are ignored

using BandArray  = std::array<float, (size_t) kNumBands>;
using ValidArray = std::array<bool,  (size_t) kNumBands>;

inline double bandCentre (int i) noexcept { return 1000.0 * std::pow (2.0, (i - 17) / 3.0); }
inline double bandLower  (int i) noexcept { return bandCentre (i) * std::pow (2.0, -1.0 / 6.0); }
inline double bandUpper  (int i) noexcept { return bandCentre (i) * std::pow (2.0,  1.0 / 6.0); }

//==============================================================================
struct BandResult
{
    BandResult() { bandDb.fill (kFloorDb); valid.fill (false); }

    BandArray bandDb;          // mean power per band, dB (full-scale mean-square)
    ValidArray valid;
    float totalDb = kFloorDb;  // overall RMS level (dBFS, gated)
    float lufs    = kFloorDb;  // gated integrated loudness (BS.1770 / EBU R128)
    int frames = 0;
    double seconds = 0.0;
    double sampleRate = 0.0;
    bool hasData() const noexcept { return frames > 0; }
};

//==============================================================================
// ITU-R BS.1770 K-weighted, gated integrated loudness (LUFS).
class LoudnessMeter
{
public:
    void prepare (double sr)
    {
        sampleRate = sr;
        subLen = (int) std::lround (sr * 0.1);
        computeCoefficients();
        reset();
    }

    void reset()
    {
        for (auto& s : state) for (auto& st : s) st = { 0.0, 0.0 };
        subAcc = { 0.0, 0.0 };
        recent.fill (0.0);
        subFill = 0; recentIdx = 0; recentCount = 0;
        blocks.clear();
    }

    void push (const float* const* d, int nCh, int n)
    {
        if (subLen <= 0 || nCh <= 0) return;
        const int c = std::min (nCh, 2);
        for (int i = 0; i < n; ++i)
        {
            for (int ch = 0; ch < c; ++ch)
            {
                double x = (double) d[ch][i];
                if (! std::isfinite (x)) x = 0.0;
                const double y = process (ch, x);
                subAcc[(size_t) ch] += y * y;
            }
            if (++subFill >= subLen)
            {
                double p = 0.0;
                for (int ch = 0; ch < c; ++ch) p += subAcc[(size_t) ch] / (double) subLen;
                if (c == 1) p *= 2.0;     // treat mono as dual-mono, like playback on two speakers
                recent[(size_t) recentIdx] = p;
                recentIdx = (recentIdx + 1) % 4;
                if (++recentCount >= 4)
                    blocks.push_back ((recent[0] + recent[1] + recent[2] + recent[3]) * 0.25);
                subAcc = { 0.0, 0.0 };
                subFill = 0;
            }
        }
    }

    // windowSeconds <= 0 : use everything since reset
    float integrated (double windowSeconds) const
    {
        if (blocks.empty()) return kFloorDb;
        size_t n = blocks.size();
        if (windowSeconds > 0.0) n = std::min (n, (size_t) std::max (1.0, windowSeconds * 10.0));
        const size_t start = blocks.size() - n;
        const double absGate = std::pow (10.0, (-70.0 + 0.691) / 10.0);

        double sum = 0.0; size_t cnt = 0;
        for (size_t i = start; i < blocks.size(); ++i)
            if (blocks[i] > absGate) { sum += blocks[i]; ++cnt; }
        if (cnt == 0) return kFloorDb;

        const double relGate = (sum / (double) cnt) * 0.1;   // -10 LU
        double sum2 = 0.0; size_t cnt2 = 0;
        for (size_t i = start; i < blocks.size(); ++i)
            if (blocks[i] > absGate && blocks[i] > relGate) { sum2 += blocks[i]; ++cnt2; }
        if (cnt2 == 0) return kFloorDb;
        return (float) (-0.691 + 10.0 * std::log10 (sum2 / (double) cnt2));
    }

private:
    struct Biquad { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0; };

    void computeCoefficients()
    {
        const double pi = juce::MathConstants<double>::pi;
        {   // stage 1: high shelf
            const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
            const double K = std::tan (pi * f0 / sampleRate);
            const double Vh = std::pow (10.0, G / 20.0);
            const double Vb = std::pow (Vh, 0.4996667741545416);
            const double a0 = 1.0 + K / Q + K * K;
            bq[0].b0 = (Vh + Vb * K / Q + K * K) / a0;
            bq[0].b1 = 2.0 * (K * K - Vh) / a0;
            bq[0].b2 = (Vh - Vb * K / Q + K * K) / a0;
            bq[0].a1 = 2.0 * (K * K - 1.0) / a0;
            bq[0].a2 = (1.0 - K / Q + K * K) / a0;
        }
        {   // stage 2: high pass (RLB)
            const double f0 = 38.13547087602444, Q = 0.5003270373238773;
            const double K = std::tan (pi * f0 / sampleRate);
            const double a0 = 1.0 + K / Q + K * K;
            bq[1].b0 = 1.0; bq[1].b1 = -2.0; bq[1].b2 = 1.0;
            bq[1].a1 = 2.0 * (K * K - 1.0) / a0;
            bq[1].a2 = (1.0 - K / Q + K * K) / a0;
        }
    }

    double process (int ch, double x)
    {
        for (int s = 0; s < 2; ++s)
        {
            auto& st = state[(size_t) ch][(size_t) s];
            const auto& c = bq[(size_t) s];
            const double y = c.b0 * x + st[0];
            st[0] = c.b1 * x - c.a1 * y + st[1];
            st[1] = c.b2 * x - c.a2 * y;
            x = y;
        }
        return x;
    }

    double sampleRate = 0.0;
    int subLen = 0, subFill = 0, recentIdx = 0, recentCount = 0;
    std::array<Biquad, 2> bq;
    std::array<std::array<std::array<double, 2>, 2>, 2> state {};
    std::array<double, 2> subAcc { 0.0, 0.0 };
    std::array<double, 4> recent {};
    std::vector<double> blocks;
};

//==============================================================================
// Long-term averaged 1/3-octave power spectrum + loudness of a stream of audio.
class BandAnalyzerCore
{
public:
    BandAnalyzerCore() : fft (kFftOrder)
    {
        window.resize ((size_t) kFftSize);
        double sumSq = 0.0;
        for (int n = 0; n < kFftSize; ++n)
        {
            const double w = 0.5 * (1.0 - std::cos (2.0 * juce::MathConstants<double>::pi * n / kFftSize));
            window[(size_t) n] = (float) w;
            sumSq += w * w;
        }
        calibration = 2.0 / ((double) kFftSize * sumSq);
        fftBuffer.assign ((size_t) (2 * kFftSize), 0.0f);
        for (auto& f : frame)   f.assign ((size_t) kFftSize, 0.0f);
        for (auto& p : pending) p.assign ((size_t) kHop, 0.0f);
        sumP.fill (0.0);
    }

    void prepare (double sr, double forgetSecs)
    {
        sampleRate = sr;
        buildBandMap();
        loudness.prepare (sr);
        setForgetSeconds (forgetSecs);
        reset();
    }

    void setForgetSeconds (double s)
    {
        forgetSeconds = s;
        alpha = (s <= 0.0 || sampleRate <= 0.0) ? 1.0 : std::exp (-((double) kHop / sampleRate) / s);
    }

    void reset()
    {
        for (auto& f : frame)   std::fill (f.begin(), f.end(), 0.0f);
        for (auto& p : pending) std::fill (p.begin(), p.end(), 0.0f);
        sumP.fill (0.0);
        weightSum = 0.0; pendingFill = 0; filled = 0; accepted = 0;
        loudness.reset();
    }

    void push (const float* const* data, int numCh, int numSamples)
    {
        if (sampleRate <= 0.0 || numCh <= 0 || numSamples <= 0) return;
        chUsed = std::min (numCh, 2);
        loudness.push (data, chUsed, numSamples);

        int done = 0;
        while (done < numSamples)
        {
            const int n = std::min (kHop - pendingFill, numSamples - done);
            for (int ch = 0; ch < chUsed; ++ch)
                std::memcpy (pending[(size_t) ch].data() + pendingFill, data[ch] + done, sizeof (float) * (size_t) n);
            pendingFill += n;
            done += n;

            if (pendingFill == kHop)
            {
                for (int ch = 0; ch < chUsed; ++ch)
                {
                    auto& f = frame[(size_t) ch];
                    std::memmove (f.data(), f.data() + kHop, sizeof (float) * (size_t) (kFftSize - kHop));
                    std::memcpy (f.data() + (kFftSize - kHop), pending[(size_t) ch].data(), sizeof (float) * (size_t) kHop);
                }
                pendingFill = 0;
                filled = std::min (filled + kHop, kFftSize);
                if (filled >= kFftSize) processFrame();
            }
        }
    }

    BandResult getResult() const
    {
        BandResult r;
        r.valid = validMask;
        r.sampleRate = sampleRate;
        r.frames = accepted;
        r.seconds = sampleRate > 0.0 ? (double) accepted * kHop / sampleRate : 0.0;
        if (weightSum > 0.0)
        {
            double tot = 0.0;
            for (size_t b = 0; b < (size_t) kNumBands; ++b)
            {
                const double p = sumP[b] / weightSum;
                if (validMask[b]) tot += p;
                r.bandDb[b] = (float) (10.0 * std::log10 (std::max (p, 1.0e-14)));
            }
            r.totalDb = (float) (10.0 * std::log10 (std::max (tot, 1.0e-14)));
            r.lufs = loudness.integrated (forgetSeconds);
        }
        return r;
    }

private:
    void buildBandMap()
    {
        const double nyq = sampleRate * 0.5;
        const double binHz = sampleRate / (double) kFftSize;
        for (size_t b = 0; b < (size_t) kNumBands; ++b)
        {
            const double lo = bandLower ((int) b), hi = bandUpper ((int) b);
            validMask[b] = (nyq - lo) >= 0.5 * (hi - lo);
            if (! validMask[b]) { binLo[b] = binHi[b] = kFftSize / 2; binScale[b] = 0.0; continue; }

            int kLo = std::max (1, (int) std::ceil (lo / binHz));
            int kHi = std::min (kFftSize / 2, (int) std::ceil (hi / binHz) - 1);
            if (kHi < kLo)
                kLo = kHi = std::clamp ((int) std::lround (bandCentre ((int) b) / binHz), 1, kFftSize / 2);
            binLo[b] = kLo; binHi[b] = kHi;
            binScale[b] = (hi - lo) / ((double) (kHi - kLo + 1) * binHz);
        }
    }

    void processFrame()
    {
        std::array<double, (size_t) kNumBands> bandP {};
        double ms = 0.0;

        for (int ch = 0; ch < chUsed; ++ch)
        {
            const float* x = frame[(size_t) ch].data();
            for (int n = 0; n < kFftSize; ++n)
            {
                ms += (double) x[n] * (double) x[n];
                fftBuffer[(size_t) n] = x[n] * window[(size_t) n];
            }
            std::fill (fftBuffer.begin() + kFftSize, fftBuffer.end(), 0.0f);
            fft.performFrequencyOnlyForwardTransform (fftBuffer.data(), true);

            for (size_t b = 0; b < (size_t) kNumBands; ++b)
            {
                if (! validMask[b]) continue;
                double s = 0.0;
                for (int k = binLo[b]; k <= binHi[b]; ++k)
                    s += (double) fftBuffer[(size_t) k] * (double) fftBuffer[(size_t) k];
                bandP[b] += s * binScale[b];
            }
        }

        ms /= (double) kFftSize * (double) chUsed;
        if (! std::isfinite (ms) || ms < kGatePower) return;   // silence / garbage: ignore

        const double norm = calibration / (double) chUsed;
        for (size_t b = 0; b < (size_t) kNumBands; ++b)
            sumP[b] = sumP[b] * alpha + bandP[b] * norm;
        weightSum = weightSum * alpha + 1.0;
        ++accepted;
    }

    juce::dsp::FFT fft;
    std::vector<float> window, fftBuffer;
    std::array<std::vector<float>, 2> frame, pending;
    double calibration = 0.0;
    double sampleRate = 0.0, forgetSeconds = 0.0, alpha = 1.0;
    std::array<int, (size_t) kNumBands> binLo {}, binHi {};
    std::array<double, (size_t) kNumBands> binScale {};
    ValidArray validMask {};
    std::array<double, (size_t) kNumBands> sumP {};
    double weightSum = 0.0;
    int pendingFill = 0, filled = 0, chUsed = 2, accepted = 0;
    LoudnessMeter loudness;
};

//==============================================================================
// How the two spectra are put on the same level before comparing.
enum class Anchor { Loudness = 0, Rms = 1, Mids = 2 };

inline BandArray normalise (const BandResult& r, Anchor a)
{
    double anchorDb = 0.0;
    if (a == Anchor::Loudness)
        anchorDb = r.lufs;
    else if (a == Anchor::Rms)
        anchorDb = r.totalDb;
    else
    {
        double p = 0.0;
        for (int b = kMidFirstBand; b <= kMidLastBand; ++b)
            if (r.valid[(size_t) b]) p += std::pow (10.0, r.bandDb[(size_t) b] / 10.0);
        anchorDb = 10.0 * std::log10 (std::max (p, 1.0e-14));
    }
    BandArray out;
    for (size_t b = 0; b < (size_t) kNumBands; ++b) out[b] = r.bandDb[b] - (float) anchorDb;
    return out;
}

struct TargetCurve
{
    bool valid = false;
    int numRefs = 0;
    BandArray mean {}, minV {}, maxV {};
    ValidArray bandValid {};
    float totalDb = kFloorDb;   // average RMS of references
    float lufs = kFloorDb;      // average loudness of references
};

inline TargetCurve buildTarget (const std::vector<BandResult>& refs, Anchor a)
{
    TargetCurve t;
    if (refs.empty()) return t;
    t.valid = true;
    t.numRefs = (int) refs.size();
    t.bandValid.fill (true);
    t.minV.fill (1.0e9f);
    t.maxV.fill (-1.0e9f);
    double tot = 0.0, lf = 0.0;
    std::array<double, (size_t) kNumBands> sum {};
    for (const auto& r : refs)
    {
        const auto n = normalise (r, a);
        for (size_t b = 0; b < (size_t) kNumBands; ++b)
        {
            sum[b] += n[b];
            t.minV[b] = std::min (t.minV[b], n[b]);
            t.maxV[b] = std::max (t.maxV[b], n[b]);
            t.bandValid[b] = t.bandValid[b] && r.valid[b];
        }
        tot += r.totalDb;
        lf += r.lufs;
    }
    for (size_t b = 0; b < (size_t) kNumBands; ++b) t.mean[b] = (float) (sum[b] / (double) refs.size());
    t.totalDb = (float) (tot / (double) refs.size());
    t.lufs = (float) (lf / (double) refs.size());
    return t;
}

//==============================================================================
struct ZoneDef { const char* name; double loHz, hiHz; int first, last; };

inline const std::array<ZoneDef, 7>& zoneDefs()
{
    static const std::array<ZoneDef, 7> z {{
        { "Sub",         20.0,    100.0,   0,  7 },
        { "Bass",        100.0,   250.0,   8, 11 },
        { "Low-Mids",    250.0,   500.0,  12, 14 },
        { "Mids",        500.0,  2000.0,  15, 20 },
        { "Upper-Mids", 2000.0,  5000.0,  21, 24 },
        { "Highs",      5000.0, 10000.0,  25, 27 },
        { "Air",       10000.0, 20000.0,  28, 30 } }};
    return z;
}

struct ZoneResult
{
    bool valid = false;
    float avgDiff = 0.0f;      // + = your track has more energy than the reference
    float worstDiff = 0.0f;
    int worstBand = 0;
    int status = 0;            // -1 too little, 0 ok, +1 too much
    bool uneven = false;       // average OK, but one band is far off
    float suggestedDb = 0.0f;  // change to apply (rounded to 0.5 dB)
};

struct Comparison
{
    bool hasRef = false, hasLive = false, hasBoth = false;
    int numRefs = 0;
    BandArray ref {}, refMin {}, refMax {}, live {}, diff {};
    ValidArray refValid {}, liveValid {}, valid {};
    std::array<ZoneResult, 7> zones {};
    float score = 0.0f;           // 0..100
    float tolerance = 1.5f;
    float refGainLufsDb = 0.0f;   // gain to apply to the reference to match your loudness (LUFS)
    float refGainRmsDb = 0.0f;    // same, by RMS
    bool lufsOk = false;
    float liveLufs = kFloorDb, refLufs = kFloorDb;
};

inline Comparison compare (const BandResult& live, const TargetCurve& target, Anchor anchor, float tolerance)
{
    Comparison c;
    c.tolerance = tolerance;
    c.hasRef = target.valid;
    c.hasLive = live.hasData();
    c.numRefs = target.numRefs;
    c.refValid = target.bandValid;
    c.liveValid = live.valid;

    if (c.hasRef) { c.ref = target.mean; c.refMin = target.minV; c.refMax = target.maxV; }
    if (c.hasLive) c.live = normalise (live, anchor);
    c.hasBoth = c.hasRef && c.hasLive;
    if (! c.hasBoth) return c;

    c.liveLufs = live.lufs;
    c.refLufs = target.lufs;
    c.lufsOk = live.lufs > -100.0f && target.lufs > -100.0f;
    c.refGainLufsDb = c.lufsOk ? live.lufs - target.lufs : 0.0f;
    c.refGainRmsDb = live.totalDb - target.totalDb;

    for (size_t b = 0; b < (size_t) kNumBands; ++b)
    {
        c.valid[b] = target.bandValid[b] && live.valid[b];
        c.diff[b] = c.valid[b] ? c.live[b] - c.ref[b] : 0.0f;
    }

    const auto& defs = zoneDefs();
    for (size_t zi = 0; zi < defs.size(); ++zi)
    {
        auto& z = c.zones[zi];
        double sum = 0.0; int cnt = 0;
        for (int b = defs[zi].first; b <= defs[zi].last; ++b)
        {
            if (! c.valid[(size_t) b]) continue;
            sum += c.diff[(size_t) b]; ++cnt;
            if (cnt == 1 || std::abs (c.diff[(size_t) b]) > std::abs (z.worstDiff))
            { z.worstDiff = c.diff[(size_t) b]; z.worstBand = b; }
        }
        if (cnt == 0) continue;
        z.valid = true;
        z.avgDiff = (float) (sum / cnt);
        z.status = z.avgDiff > tolerance ? 1 : (z.avgDiff < -tolerance ? -1 : 0);
        z.uneven = z.status == 0 && std::abs (z.worstDiff) > 2.0f * tolerance;
        z.suggestedDb = z.status != 0 ? std::round (-z.avgDiff * 2.0f) * 0.5f : 0.0f;
    }

    double sq = 0.0; int n = 0;
    for (size_t b = 0; b < (size_t) kNumBands; ++b)
        if (c.valid[b]) { sq += (double) c.diff[b] * c.diff[b]; ++n; }
    const double rms = n > 0 ? std::sqrt (sq / n) : 0.0;
    c.score = (float) std::clamp (100.0 - 12.0 * rms, 0.0, 100.0);
    return c;
}
} // namespace refmatch
