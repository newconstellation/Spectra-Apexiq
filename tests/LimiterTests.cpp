#include "dsp/Crossover.h"
#include "dsp/LimiterEngine.h"
#include "dsp/Stages.h"
#include "dsp/TruePeak.h"

#include <gtest/gtest.h>

#include <algorithm>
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
