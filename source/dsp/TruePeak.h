#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace apx::dsp
{

/** Estimates the true (inter-sample) peak of a signal: 8x polyphase
    interpolation with a 192-tap Kaiser-windowed sinc (24 taps per phase).
    BS.1770-4's suggested 4x / 8-tap filter reads up to 2-4 dB low at
    18-20 kHz, which let the limiter's output reach -0.5 dBTP against a
    -1.0 ceiling on bright material (v0.0.7 audit); this one stays within
    about 0.1 dB to 20 kHz at 48 kHz. Returns the largest magnitude of the
    sample and the seven points between it and the previous one, `delay`
    samples late. One channel. */
class TruePeakDetector
{
public:
    static constexpr int taps = 24, phases = 8;
    static constexpr int delay = taps / 2;

    TruePeakDetector() noexcept
    {
        // h[n] at 8x: sinc((n - length/2) / 8), so phase 0 passes input samples unchanged.
        constexpr int length = taps * phases;
        const double beta = 8.0;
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
                const int n = t * phases + p;                // tap index at the 8x rate
                const double centre = length / 2.0;               // phase 0, tap taps/2 = an input sample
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
        // The history is kept twice over (pos and pos + taps), so each
        // phase reads one contiguous run, newest first, with no wrap.
        pos = (pos + taps - 1) % taps;
        history[(size_t) pos] = x;
        history[(size_t) (pos + taps)] = x;
        const double* h = history.data() + pos;
        // Phase 0 is the input itself, delayed (a centred sinc tap of 1).
        double peak = std::abs (h[delay]);
        for (int p = 1; p < phases; ++p)
        {
            const auto& c = coefficients[(size_t) p];
            double y = 0.0;
            for (int t = 0; t < taps; ++t)
                y += c[(size_t) t] * h[t];
            peak = std::max (peak, std::abs (y));
        }
        return peak;
    }

private:
    std::array<std::array<double, taps>, phases> coefficients {};
    std::array<double, 2 * taps> history {};
    int pos = 0;
};

} // namespace apx::dsp
