#include "dsp/Crossover.h"
#include "dsp/LimiterEngine.h"
#include "dsp/Stages.h"
#include "dsp/TruePeak.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdio>
#include <utility>
#include <cmath>
#include <numbers>
#include <random>
#include <vector>

using namespace apx::dsp;

namespace
{
    constexpr double fs = 48000.0;
    double db (double x) { return 20.0 * std::log10 (std::max (x, 1e-12)); }
}

TEST (FourBandSplit, BandsAddBackFlat)
{
    // Flat in power (the sum is an allpass; the engine never outputs it, see
    // MultibandWithoutReductionLeavesTheSignalUntouched).
    for (const double f : { 30.0, 90.0, 120.0, 400.0, 1000.0, 3000.0, 6000.0, 12000.0, 18000.0 })
    {
        FourBandSplit split;
        split.setCrossovers (120.0, 1000.0, 6000.0, fs);
        double powerIn = 0.0, powerOut = 0.0;
        const int n = (int) fs;
        for (int i = 0; i < n; ++i)
        {
            const auto x = std::sin (2.0 * std::numbers::pi * f * i / fs);
            std::array<double, 4> b;
            split.process (0, x, b);
            if (i > n / 2)
            {
                powerIn += x * x;
                const auto y = b[0] + b[1] + b[2] + b[3];
                powerOut += y * y;
            }
        }
        EXPECT_NEAR (10.0 * std::log10 (powerOut / powerIn), 0.0, 0.02) << f << " Hz";
    }
}

TEST (FourBandSplit, EachBandKeepsItsRange)
{
    FourBandSplit split;
    split.setCrossovers (120.0, 1000.0, 6000.0, fs);
    std::array<double, 4> peak {};
    for (int i = 0; i < (int) fs; ++i)
    {
        std::array<double, 4> b;
        split.process (0, std::sin (2.0 * std::numbers::pi * 400.0 * i / fs), b);
        if (i > (int) fs / 2)
            for (size_t k = 0; k < 4; ++k)
                peak[k] = std::max (peak[k], std::abs (b[k]));
    }
    EXPECT_GT (db (peak[1]), -1.0);          // 400 Hz is in Low-Mid
    EXPECT_LT (db (peak[0]), -20.0);
    EXPECT_LT (db (peak[2]), -20.0);
    EXPECT_LT (db (peak[3]), -60.0);
}

TEST (Clipper, NeverPassesTheThresholdAndIsLinearBelowTheKnee)
{
    for (auto shape : { Clipper::Shape::smooth, Clipper::Shape::hard, Clipper::Shape::warm })
    {
        double last = -10.0;
        for (double x = -4.0; x <= 4.0; x += 0.001)
        {
            const auto y = Clipper::process (x, 0.8, 0.3, shape);
            EXPECT_LE (std::abs (y), 0.8 + 1e-12);
            EXPECT_GE (y, last - 1e-12);   // monotonic
            last = y;
        }
        EXPECT_DOUBLE_EQ (Clipper::process (0.3, 0.8, 0.3, shape), 0.3);
    }
}

TEST (TruePeakDetector, FindsThePeakBetweenSamples)
{
    // fs/4 sine at 45 degrees: every sample sits at 0.707 of the true peak (-3 dB).
    TruePeakDetector d;
    double samplePeak = 0.0, truePeak = 0.0;
    for (int i = 0; i < 2000; ++i)
    {
        const auto x = std::sin (std::numbers::pi / 2.0 * i + std::numbers::pi / 4.0);
        const auto t = d.process (x);
        if (i > 100)
        {
            samplePeak = std::max (samplePeak, std::abs (x));
            truePeak = std::max (truePeak, t);
        }
    }
    EXPECT_NEAR (db (samplePeak), -3.01, 0.05);
    EXPECT_NEAR (db (truePeak), 0.0, 0.3);
}

namespace
{
    /** Noise bursts and drum-like hits up to `overDb` over the ceiling. */
    std::vector<double> testSignal (int n, double peakDb, unsigned seed)
    {
        std::mt19937 rng (seed);
        std::normal_distribution<double> noise (0.0, 1.0);
        std::vector<double> x ((size_t) n);
        for (int i = 0; i < n; ++i)
        {
            const auto t = i / fs;
            const auto hit = std::exp (-std::fmod (t, 0.25) / 0.03);
            const auto body = 0.3 * std::sin (2.0 * std::numbers::pi * 60.0 * t);
            x[(size_t) i] = (0.15 * noise (rng) + hit * 0.6 * noise (rng) + body);
        }
        const auto peak = *std::max_element (x.begin(), x.end(), [] (double a, double b) { return std::abs (a) < std::abs (b); });
        const auto g = std::pow (10.0, peakDb / 20.0) / std::abs (peak);
        for (auto& v : x)
            v *= g;
        return x;
    }
}

TEST (TruePeakLimiter, NeverLetsASamplePassTheCeiling)
{
    for (const double look : { 0.5, 1.5, 5.0 })
        for (const double knee : { 0.0, 2.0 })
        {
            TruePeakLimiter lim;
            lim.prepare (fs, 1);
            lim.setCeiling (-1.0);
            lim.setKnee (knee);
            lim.setTruePeak (false);
            lim.setWindow (look);
            lim.setRelease (10.0, 100.0);
            const auto x = testSignal ((int) fs * 2, 12.0, 7);
            double worst = -100.0;
            for (auto v : x)
            {
                double l = v, r = -0.7 * v;
                lim.process (l, r);
                worst = std::max ({ worst, db (std::abs (l)), db (std::abs (r)) });
            }
            EXPECT_LE (worst, -1.0 + 1e-9) << "look " << look << " knee " << knee;
            EXPECT_GT (worst, -1.6);
        }
}

TEST (TruePeakLimiter, QuietSignalIsTheInputDelayedByTheLatency)
{
    for (const int factor : { 1, 2, 4, 8 })
    {
        TruePeakLimiter lim;
        lim.prepare (fs, factor);
        lim.setCeiling (-1.0);
        lim.setKnee (0.0);
        const auto latency = TruePeakLimiter::latency (fs, factor);
        EXPECT_EQ (latency % factor, 0);
        std::vector<double> out;
        for (int i = 0; i < 4000; ++i)
        {
            double l = i == 100 ? 0.5 : 0.0, r = l;
            lim.process (l, r);
            out.push_back (l);
        }
        EXPECT_DOUBLE_EQ (out[(size_t) (100 + latency)], 0.5) << factor;
    }
}

TEST (TruePeakLimiter, LookaheadDoesNotChangeTheLatency)
{
    TruePeakLimiter lim;
    lim.prepare (fs, 1);
    lim.setCeiling (-1.0);
    lim.setKnee (0.0);
    lim.setWindow (0.5);
    const auto latency = TruePeakLimiter::latency (fs, 1);
    int found = -1;
    for (int i = 0; i < 2000; ++i)
    {
        double l = i == 10 ? 0.5 : 0.0, r = l;
        lim.process (l, r);
        if (l > 0.4)
            found = i;
    }
    EXPECT_EQ (found, 10 + latency);
}

TEST (TruePeakLimiter, TruePeakModeCatchesInterSampleOvers)
{
    // fs/4 at 45 degrees with sample peaks at the ceiling: the true peak is 3 dB over.
    auto run = [] (bool truePeak)
    {
        TruePeakLimiter lim;
        lim.prepare (fs, 1);
        lim.setCeiling (-1.0);
        lim.setKnee (0.0);
        lim.setTruePeak (truePeak);
        TruePeakDetector meter;
        double worst = 0.0;
        const auto a = std::pow (10.0, -1.0 / 20.0);
        for (int i = 0; i < 20000; ++i)
        {
            double l = a * std::sin (std::numbers::pi / 2.0 * i + std::numbers::pi / 4.0) / std::sin (std::numbers::pi / 4.0), r = l;
            lim.process (l, r);
            const auto t = meter.process (l);
            if (i > 2000)
                worst = std::max (worst, t);
        }
        return db (worst);
    };
    EXPECT_GT (run (false), -0.5);   // sample peaks at -1, the true peak near +2
    EXPECT_LT (run (true), -0.7);
}

namespace
{
    LimiterEngine::Settings transparent()
    {
        LimiterEngine::Settings s;
        s.tone = LimiterEngine::Tone::clean;
        s.clipOn = false;
        s.multibandOn = false;
        s.guardOn = false;
        s.kneeDb = 0.0;
        return s;
    }
}

TEST (LimiterEngine, QuietSignalPassesUnchangedAtTheLatency)
{
    LimiterEngine e;
    e.setSettings (transparent());
    e.prepare (fs, 1);
    const auto latency = LimiterEngine::latency (fs, 1);
    const int n = 6000;
    std::vector<float> l ((size_t) n, 0.0f), r ((size_t) n, 0.0f);
    l[100] = r[100] = 0.25f;
    e.process (l.data(), r.data(), n);
    e.processFinal (l.data(), r.data(), n);
    EXPECT_NEAR (l[(size_t) (100 + latency)], 0.25f, 1e-6);
}

namespace
{
    /** Multiband GR on drum hits over a held body, guard on or off. */
    double multibandOnHits (bool guard)
    {
        LimiterEngine e;
        auto s = transparent();
        s.multibandOn = true;
        s.depth = 1.0;
        s.guardOn = guard;
        s.guardAmount = 1.0;
        e.setSettings (s);
        e.prepare (fs, 1);
        const int n = (int) fs * 3;
        std::vector<float> l ((size_t) n), r;
        std::mt19937 rng (3);
        std::normal_distribution<double> noise (0.0, 1.0);
        for (int i = 0; i < n; ++i)
        {
            const auto t = i / fs;
            const auto hit = std::fmod (t, 0.5) < 0.04 ? std::exp (-std::fmod (t, 0.5) / 0.01) : 0.0;
            l[(size_t) i] = (float) (0.2 * std::sin (2.0 * std::numbers::pi * 220.0 * t) + 1.2 * hit * noise (rng));
        }
        r = l;
        double total = 0.0;
        for (int start = 0; start < n; start += 480)
        {
            e.process (l.data() + start, r.data() + start, 480);
            if (start > n / 3)
                total += e.takeMeters().multiband;
            else
                e.takeMeters();
        }
        return total;
    }
}

TEST (LimiterEngine, TransientGuardHoldsTheMultibandBackOnHits)
{
    const auto without = multibandOnHits (false), with = multibandOnHits (true);
    EXPECT_GT (without, 0.0);
    EXPECT_LT (with, 0.7 * without);
}

TEST (LimiterEngine, OutputStaysUnderTheCeilingWithEveryStageOn)
{
    for (const bool truePeak : { false, true })
    {
        LimiterEngine e;
        LimiterEngine::Settings s;   // defaults: everything on
        s.tone = LimiterEngine::Tone::tape;
        s.colourAutoGain = false;
        s.colourDriveDb = 12.0;
        s.truePeakDetect = truePeak;
        e.setSettings (s);
        e.prepare (fs, 1);
        const auto x = testSignal ((int) fs, 10.0, 11);
        std::vector<float> l (x.begin(), x.end()), r (l);
        e.process (l.data(), r.data(), (int) l.size());
        e.processFinal (l.data(), r.data(), (int) l.size());
        double worst = -100.0;
        for (size_t i = 0; i < l.size(); ++i)
            worst = std::max ({ worst, db (std::abs (l[i])), db (std::abs (r[i])) });
        EXPECT_LE (worst, -1.0 + 1e-5) << truePeak;
    }
}

TEST (TransientDetector, RespondsToHitsNotToSteadyLevel)
{
    TransientDetector d;
    d.prepare (fs);
    d.setSensitivity (50.0);
    double steady = 0.0;
    for (int i = 0; i < 2 * (int) fs; ++i)
    {
        const auto v = d.process (0.3);
        if (i > 3 * (int) fs / 2)
            steady = std::max (steady, v);
    }
    double hit = 0.0;
    for (int i = 0; i < 2000; ++i)
        hit = std::max (hit, d.process (i < 200 ? 1.5 : 0.3));   // +14 dB
    EXPECT_LT (steady, 0.01);
    EXPECT_GT (hit, 0.9);
}

namespace
{
    double goertzel (const std::vector<float>& x, size_t from, double freq)
    {
        const auto w = 2.0 * std::numbers::pi * freq / fs;
        double re = 0.0, im = 0.0;
        for (size_t i = from; i < x.size(); ++i)
        {
            re += x[i] * std::cos (w * (double) i);
            im -= x[i] * std::sin (w * (double) i);
        }
        return std::hypot (re, im);
    }

    /** THD (%) of a 60 Hz sine driven `overDb` over the ceiling through the
        defaults, and the clipper's largest reduction once settled. */
    std::pair<double, double> lowSineThd (double overDb)
    {
        LimiterEngine e;
        LimiterEngine::Settings s;   // defaults
        e.setSettings (s);
        e.prepare (fs, 1);
        const int n = (int) fs * 4;
        const auto amp = std::pow (10.0, (s.ceilingDb + overDb) / 20.0);
        std::vector<float> l ((size_t) n);
        for (int i = 0; i < n; ++i)
            l[(size_t) i] = (float) (amp * std::sin (2.0 * std::numbers::pi * 60.0 * i / fs));
        auto r = l;
        double clip = 0.0;
        for (int start = 0; start < n; start += 480)
        {
            e.process (l.data() + start, r.data() + start, 480);
            e.processFinal (l.data() + start, r.data() + start, 480);
            const auto m = e.takeMeters();
            if (start > n / 2)
                clip = std::max (clip, m.clip);
        }
        const auto from = (size_t) (n / 2);
        const auto f = goertzel (l, from, 60.0);
        double h = 0.0;
        for (int k = 2; k <= 30; ++k)
            h += std::pow (goertzel (l, from, 60.0 * k), 2.0);
        return { 100.0 * std::sqrt (h) / f, clip };
    }
}

TEST (LimiterEngine, SustainedBassIsLimitedNotSplattered)
{
    // Sustained low end should be turned down by the limiters, not clipped or
    // modulated inside each cycle (the "splat" of v0.0.1).
    for (const double over : { 3.0, 6.0, 10.0 })
    {
        const auto [thd, clip] = lowSineThd (over);
        std::printf ("60 Hz +%.0f dB: THD %.3f %%, clip %.2f dB\n", over, thd, clip);
        EXPECT_LT (thd, 1.0) << over;
        EXPECT_LT (clip, 0.1) << over;
    }
}

TEST (LimiterEngine, MultibandWithoutReductionLeavesTheSignalUntouched)
{
    // Limited material through the multiband stage with nothing to reduce: the
    // output is the input (no allpass phase rotation lifting its peaks).
    LimiterEngine e;
    LimiterEngine::Settings s;
    s.tone = LimiterEngine::Tone::clean;
    s.clipOn = false;
    s.truePeakOn = false;
    s.multibandOn = true;
    s.depth = 0.0;
    e.setSettings (s);
    e.prepare (fs, 1);
    std::vector<float> l ((size_t) fs), r;
    for (size_t i = 0; i < l.size(); ++i)   // a clipped square-ish 80 Hz + 3 kHz
        l[i] = (float) std::clamp (1.5 * std::sin (2.0 * std::numbers::pi * 80.0 * (double) i / fs)
                                   + 0.3 * std::sin (2.0 * std::numbers::pi * 3000.0 * (double) i / fs), -0.5, 0.5);
    r = l;
    const auto in = l;
    e.process (l.data(), r.data(), (int) l.size());
    const auto latency = BandSaturator::latency (1);
    double worst = 0.0;
    for (size_t i = (size_t) latency; i < l.size(); ++i)
        worst = std::max (worst, (double) std::abs (l[i] - in[i - (size_t) latency]));
    EXPECT_LT (worst, 1.0e-5);
}

TEST (LimiterEngine, GainDrivesTheSignalAfterColour)
{
    LimiterEngine e;
    auto s = transparent();
    s.truePeakOn = false;
    s.driveDb = 6.0;
    e.setSettings (s);
    e.prepare (fs, 1);
    const auto latency = LimiterEngine::latency (fs, 1);
    std::vector<float> l (6000, 0.0f), r (6000, 0.0f);
    l[100] = r[100] = 0.1f;
    e.process (l.data(), r.data(), (int) l.size());
    e.processFinal (l.data(), r.data(), (int) l.size());
    EXPECT_NEAR (l[(size_t) (100 + latency)], 0.1f * std::pow (10.0f, 6.0f / 20.0f), 1e-5);
}

TEST (LimiterEngine, ColourAtDriveZeroKeepsTheLevelWithOrWithoutAutoGain)
{
    // J: Colour on at Drive 0 must not change the level (v0.0.3 lost 12 dB
    // with Auto-gain off).
    for (const bool autoGain : { true, false })
        for (const auto tone : { LimiterEngine::Tone::tape, LimiterEngine::Tone::tube, LimiterEngine::Tone::iron })
        {
            LimiterEngine e;
            auto s = transparent();
            s.truePeakOn = false;
            s.tone = tone;
            s.colourDriveDb = 0.0;
            s.colourAutoGain = autoGain;
            e.setSettings (s);
            e.prepare (fs, 1);
            const int n = (int) fs * 2;
            std::vector<float> l ((size_t) n), r;
            for (int i = 0; i < n; ++i)
                l[(size_t) i] = (float) (0.1 * std::sin (2.0 * std::numbers::pi * 1000.0 * i / fs));
            r = l;
            e.process (l.data(), r.data(), n);
            double pIn = 0.0, pOut = 0.0;
            for (int i = n / 2; i < n; ++i)
            {
                pIn += 0.01 * std::pow (std::sin (2.0 * std::numbers::pi * 1000.0 * i / fs), 2.0);
                pOut += (double) l[(size_t) i] * l[(size_t) i];
            }
            EXPECT_NEAR (10.0 * std::log10 (pOut / pIn), 0.0, 0.3) << autoGain << " " << (int) tone;
        }
}

TEST (LimiterEngine, MultibandReductionDoesNotLiftPeaks)
{
    // A hot low band pulled down by the multiband must not raise the peaks
    // (v0.0.2/3 subtracted the bands, which left a bump at each crossover).
    LimiterEngine e;
    LimiterEngine::Settings s;
    s.tone = LimiterEngine::Tone::clean;
    s.clipOn = false;
    s.truePeakOn = false;
    s.guardOn = false;
    s.depth = 1.0;
    s.multibandThresholdDb = -6.0;
    e.setSettings (s);
    e.prepare (fs, 1);
    const int n = (int) fs * 2;
    std::vector<float> l ((size_t) n), r;
    for (int i = 0; i < n; ++i)
        l[(size_t) i] = (float) std::clamp (0.9 * std::sin (2.0 * std::numbers::pi * 70.0 * i / fs)
                                            + 0.2 * std::sin (2.0 * std::numbers::pi * 2500.0 * i / fs), -0.85, 0.85);
    r = l;
    const auto inPeak = 0.85;
    double grSum = 0.0;
    for (int start = 0; start < n; start += 480)
    {
        e.process (l.data() + start, r.data() + start, 480);
        grSum += e.takeMeters().multiband;
    }
    double outPeak = 0.0;
    for (int i = n / 2; i < n; ++i)
        outPeak = std::max (outPeak, (double) std::abs (l[(size_t) i]));
    EXPECT_GT (grSum, 10.0);                        // it is working
    EXPECT_LT (db (outPeak), db (inPeak) + 0.1);    // and not lifting the peaks
}

namespace
{
    /** Runs a mix of sines through the engine (clipper and true-peak off),
        returns the per-band multiband reduction, averaged over the second half. */
    std::array<double, 4> bandReduction (LimiterEngine::Settings s, double lowAmp, double highAmp, double sideAmp = 0.0)
    {
        s.tone = LimiterEngine::Tone::clean;
        s.clipOn = false;
        s.truePeakOn = false;
        s.guardOn = false;
        LimiterEngine e;
        e.setSettings (s);
        e.prepare (fs, 1);
        const int n = (int) fs * 2;
        std::vector<float> l ((size_t) n), r ((size_t) n);
        for (int i = 0; i < n; ++i)
        {
            const auto mid = lowAmp * std::sin (2.0 * std::numbers::pi * 60.0 * i / fs) + highAmp * std::sin (2.0 * std::numbers::pi * 8000.0 * i / fs);
            const auto side = sideAmp * std::sin (2.0 * std::numbers::pi * 3000.0 * i / fs);
            l[(size_t) i] = (float) (mid + side);
            r[(size_t) i] = (float) (mid - side);
        }
        std::array<double, 4> sum {};
        int blocks = 0;
        for (int start = 0; start < n; start += 480)
        {
            e.process (l.data() + start, r.data() + start, 480);
            const auto m = e.takeMeters();
            if (start >= n / 2)
            {
                for (size_t k = 0; k < 4; ++k)
                    sum[k] += m.band[k];
                ++blocks;
            }
        }
        for (auto& v : sum)
            v /= blocks;
        return sum;
    }
}

TEST (LimiterEngine, MultibandLeavesAMixUnderTheThresholdAlone)
{
    // The multiband acts on the overshoot of the whole mix: a mix that stays
    // under the ceiling (with the knee) is not touched, however loud one band is.
    LimiterEngine::Settings s;
    s.depth = 1.0;
    const auto gr = bandReduction (s, 0.45, 0.1);   // peak ~ -5.4 dBFS, ceiling -1
    for (size_t k = 0; k < 4; ++k)
        EXPECT_LT (gr[k], 0.01) << k;
}

TEST (LimiterEngine, MultibandTurnsDownTheBandThatCausesTheOvershoot)
{
    // Hot bass with a quiet top over the ceiling: the low band takes the
    // reduction, the high band (24 dB down) next to none beyond what Band
    // link shares out.
    LimiterEngine::Settings s;
    s.depth = 1.0;
    const auto gr = bandReduction (s, 1.4, 0.09);
    EXPECT_GT (gr[0], 2.0);
    EXPECT_LT (gr[3], s.bandLink * gr[0] + 0.05 * gr[0]);
    s.bandLink = 0.0;
    const auto unlinked = bandReduction (s, 1.4, 0.09);
    EXPECT_LT (unlinked[3], 0.05 * unlinked[0]);
}

TEST (LimiterEngine, SideOffsetSparesTheSide)
{
    // Mid/Side, the overshoot in a side-heavy high-mid band: +12 dB Side offset
    // weighs the Side quieter, so it takes far less reduction than at 0 dB.
    LimiterEngine::Settings s;
    s.depth = 1.0;
    s.midSide = true;
    s.link = 0.0;
    s.bandLink = 0.0;
    const auto neutral = bandReduction (s, 0.6, 0.0, 0.6);
    s.sideOffsetDb = 12.0;
    const auto spared = bandReduction (s, 0.6, 0.0, 0.6);
    EXPECT_GT (neutral[2], 1.0);
    EXPECT_LT (spared[2], 0.5 * neutral[2]);
}

TEST (Clipper, KneeIsSmoothAndNeverPassesTheThreshold)
{
    // Quintic knee: continuous value and slope, monotonic, capped at the threshold.
    for (const double knee : { 0.05, 0.29, 0.5 })
    {
        double prev = 0.0, prevSlope = 1.0;
        for (int i = 1; i <= 4000; ++i)
        {
            const auto u = i * 0.0005;   // 0..2
            const auto y = Clipper::curve (u, knee);
            EXPECT_LE (y, 1.0 + 1e-12);
            EXPECT_GE (y, prev - 1e-12);
            const auto slope = (y - prev) / 0.0005;
            EXPECT_LT (std::abs (slope - prevSlope), 0.02) << knee << " at " << u;
            prev = y;
            prevSlope = slope;
        }
    }
}

TEST (TruePeakDetector, ReadsHighFrequencyPeaksToWithinATenthOfADecibel)
{
    // v0.0.7 audit: the 4x / 8-tap estimator read up to 2-4 dB low at
    // 18-20 kHz, so the limiter let true peaks past the ceiling. Sines whose
    // peaks fall between the samples, at the worst phases.
    for (const double f : { 10000.0, 15000.0, 18000.0, 20000.0 })
        for (const double phase : { 0.0, 0.3, 0.5, 0.77 })
        {
            TruePeakDetector d;
            double peak = 0.0;
            for (int i = 0; i < 4800; ++i)
            {
                const auto v = d.process (std::sin (2.0 * std::numbers::pi * f * i / fs + phase));
                if (i > 200)
                    peak = std::max (peak, v);
            }
            EXPECT_NEAR (db (peak), 0.0, 0.12) << f << " Hz, phase " << phase;
        }
}
