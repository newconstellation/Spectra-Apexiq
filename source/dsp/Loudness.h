#pragma once

#include "TruePeak.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <numbers>
#include <random>

namespace apx::dsp
{

/** ITU-R BS.1770-4 / EBU R128 loudness for a stereo (or mono) signal.

    K-weighting (the two BS.1770 filters, designed for any sample rate),
    100 ms blocks; momentary = the last 400 ms, short-term = the last 3 s.
    Integrated loudness and loudness range are gated from histograms (0.1 LU
    bins), so they are exact to the bin and cost nothing to keep for hours:
    integrated from the 400 ms blocks (absolute gate -70 LUFS, relative
    -10 LU), range from the 3 s values (-70 LUFS, -20 LU, 10th to 95th
    percentile, EBU Tech 3342). The true-peak maximum is 4x interpolated.

    process() on the audio thread; the readouts are atomics and the
    histogram reads tolerate a block arriving while they run. */
class LoudnessMeter
{
public:
    static constexpr double minLufs = -70.0, maxLufs = 10.0, binWidth = 0.1;
    static constexpr int bins = 800;

    void prepare (double sampleRate) noexcept
    {
        fs = sampleRate;
        // Stage 1: high shelf (+4 dB, 1681.97 Hz); stage 2: high pass (38.14 Hz). From libebur128.
        {
            const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
            const double K = std::tan (std::numbers::pi * f0 / fs), Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416);
            const double a0 = 1.0 + K / Q + K * K;
            shelf = { (Vh + Vb * K / Q + K * K) / a0, 2.0 * (K * K - Vh) / a0, (Vh - Vb * K / Q + K * K) / a0,
                      2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0 };
        }
        {
            const double f0 = 38.13547087602444, Q = 0.5003270373238773;
            const double K = std::tan (std::numbers::pi * f0 / fs);
            const double a0 = 1.0 + K / Q + K * K;
            highPass = { 1.0, -2.0, 1.0, 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0 };
        }
        blockLength = std::max (1, (int) std::lround (0.1 * fs));
        reset();
    }

    /** Clears everything (call on the audio thread, or via requestReset()). */
    void reset() noexcept
    {
        for (auto& s : states) s = {};
        for (auto& t : tp) t.reset();
        blocks.fill (0.0);
        blockCount = 0;
        blockSum = 0.0;
        blockPos = 0;
        for (auto& b : integratedBins) b.store (0, std::memory_order_relaxed);
        for (auto& b : rangeBins) b.store (0, std::memory_order_relaxed);
        momentary.store (-120.0f);
        shortTerm.store (-120.0f);
        truePeakMax.store (-120.0f);
        overs.store (0);
        overActive = false;
    }

    void requestReset() noexcept { resetPending.store (true); }

    /** Samples over this level (dBTP) count as overs. */
    void setOverLevel (double db) noexcept { overLevel = std::pow (10.0, (db + 0.05) / 20.0); }

    void process (const float* left, const float* right, int numSamples) noexcept
    {
        if (resetPending.exchange (false))
            reset();
        const int channels = right != nullptr ? 2 : 1;
        double peak = 0.0;
        for (int i = 0; i < numSamples; ++i)
        {
            double power = 0.0, samplePeak = 0.0;
            for (int c = 0; c < channels; ++c)
            {
                const double x = c == 0 ? left[i] : right[i];
                const auto y = states[(size_t) c].run (x, shelf, highPass);
                power += y * y;
                samplePeak = std::max (samplePeak, tp[(size_t) c].process (x));
            }
            if (channels == 1)
                power *= 2.0;   // a mono signal plays on both speakers
            peak = std::max (peak, samplePeak);
            if (samplePeak > overLevel)
            {
                if (! overActive)
                    overs.fetch_add (1, std::memory_order_relaxed);
                overActive = true;
            }
            else
                overActive = false;

            blockSum += power;
            if (++blockPos >= blockLength)
                endBlock();
        }
        const auto db = (float) (20.0 * std::log10 (std::max (peak, 1.0e-9)));
        if (db > truePeakMax.load (std::memory_order_relaxed))
            truePeakMax.store (db, std::memory_order_relaxed);
    }

    float momentaryLufs() const noexcept { return momentary.load(); }
    float shortTermLufs() const noexcept { return shortTerm.load(); }
    float truePeakMaxDb() const noexcept { return truePeakMax.load(); }
    int overCount() const noexcept { return overs.load(); }

    /** Gated integrated loudness, or -120 before there is any. */
    double integratedLufs() const noexcept
    {
        std::array<int, bins> counts;
        for (int i = 0; i < bins; ++i)
            counts[(size_t) i] = integratedBins[(size_t) i].load (std::memory_order_relaxed);
        const auto absolute = gatedMean (counts, 0);
        if (absolute < -119.0)
            return -120.0;
        return gatedMean (counts, binFor (absolute - 10.0));
    }

    /** Loudness range (LU), or 0 before there is enough. */
    double loudnessRange() const noexcept
    {
        std::array<int, bins> counts;
        for (int i = 0; i < bins; ++i)
            counts[(size_t) i] = rangeBins[(size_t) i].load (std::memory_order_relaxed);
        const auto absolute = gatedMean (counts, 0);
        if (absolute < -119.0)
            return 0.0;
        const auto first = binFor (absolute - 20.0);
        long total = 0;
        for (int i = first; i < bins; ++i)
            total += counts[(size_t) i];
        if (total < 2)
            return 0.0;
        auto percentile = [&] (double p)
        {
            const auto target = (long) std::ceil (p * (double) total);
            long seen = 0;
            for (int i = first; i < bins; ++i)
            {
                seen += counts[(size_t) i];
                if (seen >= std::max (1L, target))
                    return centre (i);
            }
            return centre (bins - 1);
        };
        return percentile (0.95) - percentile (0.10);
    }

    /** The loudness of a block's mean power (with the -0.691 dB offset). */
    static double lufs (double meanPower) noexcept { return -0.691 + 10.0 * std::log10 (std::max (meanPower, 1.0e-30)); }

private:
    struct Biquad { double b0, b1, b2, a1, a2; };
    struct State
    {
        double x1 = 0, x2 = 0, y1 = 0, y2 = 0, u1 = 0, u2 = 0;
        double run (double x, const Biquad& s, const Biquad& h) noexcept
        {
            const auto y = s.b0 * x + s.b1 * x1 + s.b2 * x2 - s.a1 * y1 - s.a2 * y2;
            x2 = x1; x1 = x; y2 = y1; y1 = y;
            const auto z = h.b0 * y + h.b1 * u1 + h.b2 * u2 - h.a1 * z1 - h.a2 * z2;
            u2 = u1; u1 = y; z2 = z1; z1 = z;
            return z;
        }
        double z1 = 0, z2 = 0;
    };

    static int binFor (double lufs) noexcept
    {
        return std::clamp ((int) std::floor ((lufs - minLufs) / binWidth), 0, bins - 1);
    }
    static double centre (int bin) noexcept { return minLufs + (bin + 0.5) * binWidth; }

    /** Mean loudness (power domain) of the bins from `first` up; -120 if empty. */
    static double gatedMean (const std::array<int, bins>& counts, int first) noexcept
    {
        double power = 0.0;
        long n = 0;
        for (int i = first; i < bins; ++i)
        {
            if (counts[(size_t) i] == 0)
                continue;
            power += counts[(size_t) i] * std::pow (10.0, (centre (i) + 0.691) / 10.0);
            n += counts[(size_t) i];
        }
        return n == 0 ? -120.0 : lufs (power / (double) n);
    }

    void endBlock() noexcept
    {
        blocks[(size_t) (blockCount % 30)] = blockSum / blockLength;
        ++blockCount;
        blockSum = 0.0;
        blockPos = 0;
        auto mean = [this] (int n)
        {
            double s = 0.0;
            for (int k = 0; k < n; ++k)
                s += blocks[(size_t) ((blockCount - 1 - k) % 30)];
            return s / n;
        };
        if (blockCount >= 4)
        {
            const auto m = lufs (mean (4));
            momentary.store ((float) m);
            if (m > minLufs)
                integratedBins[(size_t) binFor (m)].fetch_add (1, std::memory_order_relaxed);
        }
        if (blockCount >= 30)
        {
            const auto st = lufs (mean (30));
            shortTerm.store ((float) st);
            if (st > minLufs)
                rangeBins[(size_t) binFor (st)].fetch_add (1, std::memory_order_relaxed);
        }
    }

    double fs = 48000.0, blockSum = 0.0, overLevel = 1.0;
    Biquad shelf {}, highPass {};
    std::array<State, 2> states {};
    std::array<TruePeakDetector, 2> tp;
    std::array<double, 30> blocks {};
    long long blockCount = 0;
    int blockLength = 4800, blockPos = 0;
    bool overActive = false;
    std::array<std::atomic<int>, bins> integratedBins {}, rangeBins {};
    std::atomic<float> momentary { -120.0f }, shortTerm { -120.0f }, truePeakMax { -120.0f };
    std::atomic<int> overs { 0 };
    std::atomic<bool> resetPending { false };
};

/** TPDF dither to 24 or 16 bits with optional noise shaping (error
    feedback): Light is first order (+6 dB at the top), Strong a 3-tap
    curve that moves more of the noise above 15 kHz. Last in the chain. */
class Dither
{
public:
    enum class Shape { flat = 0, light, strong };

    void reset() noexcept { errors = {}; }

    void setBits (int b) noexcept { bits = b; step = b > 0 ? std::pow (2.0, -(b - 1)) : 0.0; }
    void setShape (Shape s) noexcept { if (s != shape) { shape = s; reset(); } }

    void process (float* data, int channel, int numSamples) noexcept
    {
        if (bits <= 0)
            return;
        auto& e = errors[(size_t) (channel & 1)];
        for (int i = 0; i < numSamples; ++i)
        {
            double shaped = 0.0;
            switch (shape)
            {
                case Shape::light:  shaped = e[0]; break;
                case Shape::strong: shaped = 1.623 * e[0] - 0.982 * e[1] + 0.109 * e[2]; break;
                case Shape::flat:   break;
            }
            const double x = data[i] - shaped;
            const double noise = (uniform (rng) + uniform (rng)) * step;   // TPDF, +-1 LSB
            const double q = std::round ((x + noise) / step) * step;
            e[2] = e[1]; e[1] = e[0]; e[0] = q - x;
            data[i] = (float) q;
        }
    }

private:
    int bits = 0;
    double step = 0.0;
    Shape shape = Shape::flat;
    std::array<std::array<double, 3>, 2> errors {};
    std::minstd_rand rng { 0x5eed };
    std::uniform_real_distribution<double> uniform { -0.5, 0.5 };
};

} // namespace apx::dsp
