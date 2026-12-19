#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace apx::dsp
{

/** Estimates the true (inter-sample) peak of a signal: 4x polyphase
    interpolation with a 32-tap Kaiser-windowed sinc (8 taps per phase), as
    ITU-R BS.1770-4 Annex 2 suggests. Returns the largest magnitude of the
    sample and the three points between it and the previous one, `delay`
    samples late. One channel. */
class TruePeakDetector
{
public:
    static constexpr int taps = 8, phases = 4;
    static constexpr int delay = taps / 2;

    TruePeakDetector() noexcept
    {
        // h[n], n = 0..31 at 4x: sinc((n - 16) / 4), so phase 0 passes input samples unchanged.
        constexpr int length = taps * phases;
        const double beta = 6.0;
        auto bessel = [] (double x)
        {
            double sum = 1.0, term = 1.0;
            for (int k = 1; k < 30; ++k)
            {
                term *= (x / (2.0 * k)) * (x / (2.0 * k));
                sum += term;
            }
            return sum;
        };
        const double norm = bessel (beta);
        for (int p = 0; p < phases; ++p)
            for (int t = 0; t < taps; ++t)
            {
                const int n = t * phases + p;                // tap index at the 4x rate
                const double centre = length / 2.0;               // phase 0, tap 4 = an input sample
                const double x = (n - centre) / phases;
                const double sinc = std::abs (x) < 1e-12 ? 1.0 : std::sin (std::numbers::pi * x) / (std::numbers::pi * x);
                const double r = (n - centre) / (length / 2.0);
                const double w = std::abs (r) >= 1.0 ? 0.0 : bessel (beta * std::sqrt (1.0 - r * r)) / norm;
                coefficients[(size_t) p][(size_t) t] = sinc * w;
            }
    }

    void reset() noexcept { history.fill (0.0); pos = 0; }

    double process (double x) noexcept
    {
        history[(size_t) pos] = x;
        pos = (pos + 1) % taps;
        double peak = 0.0;
        for (int p = 0; p < phases; ++p)
        {
            double y = 0.0;
            for (int t = 0; t < taps; ++t)
                y += coefficients[(size_t) p][(size_t) t] * history[(size_t) ((pos + taps - 1 - t) % taps)];
            peak = std::max (peak, std::abs (y));
        }
        return peak;
    }

private:
    std::array<std::array<double, taps>, phases> coefficients {};
    std::array<double, taps> history {};
    int pos = 0;
};

} // namespace apx::dsp
