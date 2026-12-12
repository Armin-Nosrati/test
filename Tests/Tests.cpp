#include "../Source/Core.h"
#include "../Source/ReferenceLibrary.h"
#include "../Source/LiveAnalyzer.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <iostream>
#include <random>

using namespace refmatch;
static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { ++failures; std::cout << "FAIL: " << msg << "\n"; } else std::cout << "ok:   " << msg << "\n"; } while (0)

static std::vector<float> pinkNoise (double seconds, double sr, unsigned seed)
{
    std::mt19937 rng (seed);
    std::normal_distribution<float> nd (0.f, 1.f);
    const int n = (int) (seconds * sr);
    std::vector<float> out ((size_t) n);
    float b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
    for (auto& s : out)
    {
        const float w = nd (rng);
        b0 = 0.99886f * b0 + w * 0.0555179f; b1 = 0.99332f * b1 + w * 0.0750759f;
        b2 = 0.96900f * b2 + w * 0.1538520f; b3 = 0.86650f * b3 + w * 0.3104856f;
        b4 = 0.55000f * b4 + w * 0.5329522f; b5 = -0.7616f * b5 - w * 0.0168980f;
        s = 0.06f * (b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362f);
        b6 = w * 0.115926f;
    }
    return out;
}

static BandResult analyse (const std::vector<float>& l, const std::vector<float>& r, double sr, double forget = 0.0)
{
    BandAnalyzerCore core;
    core.prepare (sr, forget);
    const float* p[2] = { l.data(), r.data() };
    for (size_t pos = 0; pos < l.size(); pos += 1000)
    {
        const float* q[2] = { p[0] + pos, p[1] + pos };
        core.push (q, 2, (int) std::min<size_t> (1000, l.size() - pos));
    }
    return core.getResult();
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    const double sr = 44100.0;

    // 1. calibration with a sine: 0.5 amplitude at 1 kHz -> -9.03 dBFS RMS, LUFS about -9.7
    {
        std::vector<float> s ((size_t) (sr * 10));
        for (size_t i = 0; i < s.size(); ++i) s[i] = 0.5f * std::sin (2.0 * juce::MathConstants<double>::pi * 1000.0 * (double) i / sr);
        auto r = analyse (s, s, sr);
        std::cout << "sine rms " << r.totalDb << " lufs " << r.lufs << "\n";
        CHECK (std::abs (r.totalDb - (-9.03f)) < 0.5f, "sine RMS calibration");
        CHECK (std::abs (r.lufs - (-6.0f)) < 0.3f, "sine LUFS (1 kHz, 0.5 amp stereo ~ -6.0)");
        int peak = 0; for (int b = 0; b < kNumBands; ++b) if (r.bandDb[(size_t) b] > r.bandDb[(size_t) peak]) peak = b;
        CHECK (peak == 17, "sine falls into 1 kHz band");
    }

    // 2. low shelf +6 dB must show up as 'too much' in Sub, not in Mids/Air
    const auto n1 = pinkNoise (40, sr, 1), n2 = pinkNoise (40, sr, 2);
    auto ref = analyse (n1, n1, sr);
    std::vector<float> boosted = n2;
    {
        juce::dsp::IIR::Filter<float> f;
        f.coefficients = juce::dsp::IIR::Coefficients<float>::makeLowShelf (sr, 100.0f, 0.707f, juce::Decibels::decibelsToGain (6.0f));
        for (auto& x : boosted) x = f.processSample (x);
        for (auto& x : boosted) x *= 0.7f;   // different overall level on purpose
    }
    auto live = analyse (boosted, boosted, sr);
    for (auto a : { Anchor::Loudness, Anchor::Rms, Anchor::Mids })
    {
        auto c = compare (live, buildTarget ({ ref }, a), a, 1.5f);
        std::cout << "anchor " << (int) a << ": sub " << c.zones[0].avgDiff << " bass " << c.zones[1].avgDiff
                  << " mids " << c.zones[3].avgDiff << " air " << c.zones[6].avgDiff << " score " << c.score << "\n";
        CHECK (c.zones[0].status == 1, "Sub flagged too much");
    }
    {
        auto c = compare (live, buildTarget ({ ref }, Anchor::Mids), Anchor::Mids, 1.5f);
        CHECK (c.zones[0].avgDiff > 3.0f && c.zones[0].avgDiff < 6.5f, "Sub diff ~ +4..6 dB (mids anchor)");
        CHECK (std::abs (c.zones[3].avgDiff) < 0.8f, "Mids ~ 0 dB");
        CHECK (std::abs (c.zones[6].avgDiff) < 0.8f, "Air ~ 0 dB");
        CHECK (c.zones[0].suggestedDb < -2.5f, "suggests cutting sub");
    }
    {
        auto same = compare (analyse (n2, n2, sr), buildTarget ({ ref }, Anchor::Loudness), Anchor::Loudness, 1.5f);
        std::cout << "same material score " << same.score << "\n";
        CHECK (same.score > 90.0f, "same material scores > 90");
        // live is 0.7 gain boosted version: LUFS gain for ref should be about -3.1 (+shelf effect)
        auto c = compare (live, buildTarget ({ ref }, Anchor::Loudness), Anchor::Loudness, 1.5f);
        std::cout << "ref gain lufs " << c.refGainLufsDb << " rms " << c.refGainRmsDb << "\n";
        CHECK (c.lufsOk && std::abs (c.refGainLufsDb - c.refGainRmsDb) < 4.0f, "loudness gains plausible");
    }

    // 3. sample-rate independence
    {
        const auto m = pinkNoise (40, 48000.0, 3);
        auto r48 = analyse (m, m, 48000.0);
        auto a = normalise (ref, Anchor::Mids), b = normalise (r48, Anchor::Mids);
        double sq = 0; for (int i = 0; i < kNumBands; ++i) sq += std::pow (a[(size_t) i] - b[(size_t) i], 2);
        std::cout << "44.1k vs 48k rms diff " << std::sqrt (sq / kNumBands) << "\n";
        CHECK (std::sqrt (sq / kNumBands) < 1.2, "44.1k vs 48k give same curve");
    }

    // 4. file load through the library + state roundtrip
    {
        auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("refmatch_test.wav");
        tmp.deleteFile();
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (new juce::FileOutputStream (tmp), 48000.0, 2, 24, {}, 0));
            const auto m = pinkNoise (12, 48000.0, 4);
            juce::AudioBuffer<float> buf (2, (int) m.size());
            buf.copyFrom (0, 0, m.data(), (int) m.size()); buf.copyFrom (1, 0, m.data(), (int) m.size());
            w->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples());
        }
        ReferenceLibrary lib;
        lib.addFiles ({ tmp });
        for (int i = 0; i < 400; ++i)
        {
            if (lib.getEntries().front().status != ReferenceLibrary::Status::Analysing) break;
            juce::Thread::sleep (50);
        }
        auto e = lib.getEntries();
        CHECK (e.size() == 1 && e[0].status == ReferenceLibrary::Status::Ready, "wav reference analysed");
        if (! e.empty()) std::cout << "file lufs " << e[0].result.lufs << " rms " << e[0].result.totalDb << "\n";

        ReferenceLibrary lib2;
        lib2.fromValueTree (lib.toValueTree());
        auto e2 = lib2.getEntries();
        CHECK (e2.size() == 1 && std::abs (e2[0].result.bandDb[10] - e[0].result.bandDb[10]) < 0.01f
               && std::abs (e2[0].result.lufs - e[0].result.lufs) < 0.01f, "state roundtrip");
        tmp.deleteFile();
    }

    // 5. threaded live analyser
    {
        LiveAnalyzer la;
        la.setAverageSeconds (0.0);
        la.prepare (sr);
        const float* p[2] = { n1.data(), n1.data() };
        for (size_t pos = 0; pos + 512 <= n1.size() / 2; pos += 512)
        {
            const float* q[2] = { p[0] + pos, p[1] + pos };
            la.pushBlock (q, 2, 512);
            if (pos % 16384 == 0) juce::Thread::sleep (8);
        }
        juce::Thread::sleep (400);
        auto s = la.getSnapshot();
        std::cout << "live frames " << s.frames << " lufs " << s.lufs << "\n";
        CHECK (s.frames > 20 && s.lufs > -60.0f, "live analyser produces data");
        la.requestReset();
        juce::Thread::sleep (150);
        CHECK (la.getSnapshot().frames == 0, "live reset works");
    }

    std::cout << (failures == 0 ? "ALL PASSED\n" : "SOME FAILED\n");
    return failures;
}
