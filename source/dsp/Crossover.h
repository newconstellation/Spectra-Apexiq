#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace apx::dsp
{

/** Second-order Butterworth low/high pass, TPT state variable form (stable
    when the cutoff moves). One channel. */
class ButterworthSvf
{
public:
    void setCutoff (double hz, double rate) noexcept
    {
        const auto f = std::clamp (hz, 10.0, 0.45 * rate);
        g = std::tan (std::numbers::pi * f / rate);
        a1 = 1.0 / (1.0 + g * (g + k));
    }

    void reset() noexcept { s1 = s2 = 0.0; }

    /** Returns the low pass; `high` gets the high pass of the same input. */
    double process (double x, double& high) noexcept
    {
        const auto hp = (x - (k + g) * s1 - s2) * a1;
        const auto v1 = g * hp;
        const auto bp = v1 + s1;
        s1 = bp + v1;
        const auto v2 = g * bp;
        const auto lp = v2 + s2;
        s2 = lp + v2;
        high = hp;
        return lp;
    }

private:
    static constexpr double k = std::numbers::sqrt2;   // 1/Q, Q = 0.7071
    double g = 0.1, a1 = 1.0, s1 = 0.0, s2 = 0.0;
};

/** Linkwitz-Riley 24 dB/oct split (two Butterworth sections per side). Low +
    high is a second-order allpass: flat magnitude. One channel. */
class LinkwitzRiley
{
public:
    void setCutoff (double hz, double rate) noexcept
    {
        for (auto* f : { &lp1, &lp2, &hp1, &hp2 })
            f->setCutoff (hz, rate);
    }

    void reset() noexcept
    {
        for (auto* f : { &lp1, &lp2, &hp1, &hp2 })
            f->reset();
    }

    void process (double x, double& low, double& high) noexcept
    {
        double unused, h;
        const auto l1 = lp1.process (x, unused);
        low = lp2.process (l1, unused);
        hp1.process (x, h);
        double h2;
        hp2.process (h, h2);
        high = h2;
    }

    /** The allpass the split sums to (used to phase-match the other branch). */
    double allpass (double x) noexcept
    {
        double l, h;
        process (x, l, h);
        return l + h;
    }

private:
    ButterworthSvf lp1, lp2, hp1, hp2;
};

/** Four bands from three Linkwitz-Riley crossovers, phase matched so the
    bands add back to an allpass (flat magnitude):

        x -> split f2 -> low  -> allpass f3 -> split f1 -> band 0, band 1
                      -> high -> allpass f1 -> split f3 -> band 2, band 3

    Both branches end up with allpass(f1) * allpass(f2) * allpass(f3).
    The sum is flat in magnitude but phase rotated, which lifts the peaks of
    limited material by several dB: the limiter only detects with the bands
    and applies their reductions through DynamicEq.
    Two channels. Plain C++, no allocation. */
class FourBandSplit
{
public:
    static constexpr double minSpacing = 1.5;   // each crossover at least this ratio above the last

    void setCrossovers (double f1, double f2, double f3, double rate) noexcept
    {
        f1 = std::clamp (f1, 20.0, 0.4 * rate);
        f2 = std::clamp (std::max (f2, f1 * minSpacing), 20.0, 0.42 * rate);
        f3 = std::clamp (std::max (f3, f2 * minSpacing), 20.0, 0.44 * rate);
        for (auto& c : channels)
        {
            c.mid.setCutoff (f2, rate);
            c.low.setCutoff (f1, rate);
            c.high.setCutoff (f3, rate);
            c.apLow.setCutoff (f3, rate);
            c.apHigh.setCutoff (f1, rate);
        }
    }

    void reset() noexcept
    {
        for (auto& c : channels)
            for (auto* f : { &c.mid, &c.low, &c.high, &c.apLow, &c.apHigh })
                f->reset();
    }

    void process (int channel, double x, std::array<double, 4>& bands) noexcept
    {
        auto& c = channels[(size_t) (channel & 1)];
        double lo, hi;
        c.mid.process (x, lo, hi);
        c.low.process (c.apLow.allpass (lo), bands[0], bands[1]);
        c.high.process (c.apHigh.allpass (hi), bands[2], bands[3]);
    }

private:
    struct Channel { LinkwitzRiley mid, low, high, apLow, apHigh; };
    std::array<Channel, 2> channels;
};

/** The multiband stage's gain path: a low shelf (f1), two bells (between
    the crossovers) and a high shelf (f3), each set to its band's reduction
    every sample (Simper's trapezoidal SVF, safe to modulate). At 0 dB every
    filter is exactly a wire, so the signal is untouched until a band works,
    and a reduction is a smooth minimum-phase dip with no bump beside it
    (subtracting the split's bands from the input left a bump at each
    crossover that lifted peaks). Two channels. Plain C++, no allocation. */
class DynamicEq
{
public:
    void setFrequencies (double f1, double f2, double f3, double rate) noexcept
    {
        f1 = std::clamp (f1, 20.0, 0.4 * rate);
        f2 = std::clamp (std::max (f2, f1 * FourBandSplit::minSpacing), 20.0, 0.42 * rate);
        f3 = std::clamp (std::max (f3, f2 * FourBandSplit::minSpacing), 20.0, 0.44 * rate);
        const auto c1 = std::sqrt (f1 * f2), c2 = std::sqrt (f2 * f3);
        const std::array<double, 4> fc { f1, c1, c2, f3 };
        q[1] = std::clamp (c1 / (f2 - f1), 0.3, 2.0);
        q[2] = std::clamp (c2 / (f3 - f2), 0.3, 2.0);
        for (size_t k = 0; k < 4; ++k)
            t[k] = std::tan (std::numbers::pi * fc[k] / rate);
    }

    void reset() noexcept
    {
        for (auto& c : state)
            for (auto& st : c)
                st = {};
    }

    /** `reductionDb`: each band's reduction (dB, >= 0). */
    double process (int channel, double x, const std::array<double, 4>& reductionDb) noexcept
    {
        auto& st = state[(size_t) (channel & 1)];
        for (size_t k = 0; k < 4; ++k)
        {
            const auto db = -std::max (0.0, reductionDb[k]);   // at 0 dB the filter outputs x exactly
            const auto A = std::exp (db * (std::numbers::ln10 / 40.0));
            double g, kk, m0, m1, m2;
            if (k == 0)            // low shelf
            {
                g = t[k] / std::sqrt (A); kk = std::numbers::sqrt2;
                m0 = 1.0; m1 = kk * (A - 1.0); m2 = A * A - 1.0;
            }
            else if (k == 3)       // high shelf
            {
                g = t[k] * std::sqrt (A); kk = std::numbers::sqrt2;
                m0 = A * A; m1 = kk * (1.0 - A) * A; m2 = 1.0 - A * A;
            }
            else                   // bell
            {
                g = t[k]; kk = 1.0 / (q[k] * A);
                m0 = 1.0; m1 = kk * (A * A - 1.0); m2 = 0.0;
            }
            const auto a1 = 1.0 / (1.0 + g * (g + kk)), a2 = g * a1, a3 = g * a2;
            auto& f = st[k];
            const auto v3 = x - f.ic2;
            const auto v1 = a1 * f.ic1 + a2 * v3;
            const auto v2 = f.ic2 + a2 * f.ic1 + a3 * v3;
            f.ic1 = 2.0 * v1 - f.ic1;
            f.ic2 = 2.0 * v2 - f.ic2;
            x = m0 * x + m1 * v1 + m2 * v2;
        }
        return x;
    }

private:
    struct State { double ic1 = 0.0, ic2 = 0.0; };
    std::array<double, 4> t { 0.01, 0.02, 0.1, 0.4 }, q { 0.707, 0.5, 0.5, 0.707 };
    std::array<std::array<State, 4>, 2> state {};
};

} // namespace apx::dsp
