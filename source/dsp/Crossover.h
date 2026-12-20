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
    limited material by several dB: the limiter does not output the sum, it
    takes each band's reduction away from the untouched input instead.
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

} // namespace apx::dsp
