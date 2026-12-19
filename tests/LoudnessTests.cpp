#include "dsp/Loudness.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <vector>

using namespace apx::dsp;

namespace
{
    constexpr double fs = 48000.0;

    void feedSine (LoudnessMeter& m, double dbfs, double seconds, double freq = 997.0)
    {
        const auto a = std::pow (10.0, dbfs / 20.0);
        std::vector<float> l (4800), r (4800);
        static long long phase = 0;
        for (int b = 0; b < (int) (seconds * 10.0); ++b)
        {
            for (size_t i = 0; i < l.size(); ++i, ++phase)
                l[i] = r[i] = (float) (a * std::sin (2.0 * std::numbers::pi * freq * (double) phase / fs));
            m.process (l.data(), r.data(), (int) l.size());
        }
    }
}

TEST (LoudnessMeter, SineAtMinus23ReadsMinus23)
{
    // EBU Tech 3341 case 1: stereo 1 kHz at -23 dBFS = -23.0 LUFS (M, S, I).
    LoudnessMeter m;
    m.prepare (fs);
    feedSine (m, -23.0, 20.0);
    EXPECT_NEAR (m.momentaryLufs(), -23.0, 0.1);
    EXPECT_NEAR (m.shortTermLufs(), -23.0, 0.1);
    EXPECT_NEAR (m.integratedLufs(), -23.0, 0.1);
}

TEST (LoudnessMeter, RelativeGateIgnoresTheQuietPart)
{
    // EBU Tech 3341 case 3-like: 10 s at -36, 60 s at -23, 10 s at -36: -23.0 (the -36 parts are gated out).
    LoudnessMeter m;
    m.prepare (fs);
    feedSine (m, -36.0, 10.0);
    feedSine (m, -23.0, 60.0);
    feedSine (m, -36.0, 10.0);
    EXPECT_NEAR (m.integratedLufs(), -23.0, 0.15);
}

TEST (LoudnessMeter, RangeOfTwoLevelsTenApart)
{
    // EBU Tech 3342 case 1: 20 s at -20 then 20 s at -30 LUFS: LRA 10 LU (+-1).
    LoudnessMeter m;
    m.prepare (fs);
    feedSine (m, -20.0, 20.0);
    feedSine (m, -30.0, 20.0);
    EXPECT_NEAR (m.loudnessRange(), 10.0, 1.0);
}

TEST (LoudnessMeter, CountsOversAndTheTruePeak)
{
    LoudnessMeter m;
    m.prepare (fs);
    m.setOverLevel (-1.0);
    feedSine (m, -6.0, 1.0);
    EXPECT_EQ (m.overCount(), 0);
    EXPECT_NEAR (m.truePeakMaxDb(), -6.0, 0.2);
    feedSine (m, 0.0, 0.2, 100.0);
    EXPECT_GT (m.overCount(), 0);
}

TEST (Dither, QuantisesToTheBitDepth)
{
    Dither d;
    d.setBits (16);
    d.setShape (Dither::Shape::strong);
    std::vector<float> x (1000);
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = 0.3f * (float) std::sin (0.01 * (double) i);
    d.process (x.data(), 0, (int) x.size());
    for (auto v : x)
    {
        const auto steps = (double) v * 32768.0;
        EXPECT_NEAR (steps, std::round (steps), 1e-3);
    }
}
