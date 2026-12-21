#pragma once

#include "TruePeak.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace apx::dsp
{

namespace lim
{
    inline double toDb (double x) noexcept { return 20.0 * std::log10 (std::max (x, 1.0e-9)); }
    inline double fromDb (double db) noexcept { return std::pow (10.0, db / 20.0); }
    inline double coefficient (double seconds, double rate) noexcept
    {
        return seconds <= 0.0 ? 0.0 : std::exp (-1.0 / (seconds * rate));
    }
    /** dB over the threshold through a quadratic soft knee centred on it. */
    inline double overshoot (double x, double threshold, double knee) noexcept
    {
        const auto over = x - threshold;
        if (knee > 0.0 && over > -0.5 * knee && over < 0.5 * knee)
        {
            const auto t = over + 0.5 * knee;
            return t * t / (2.0 * knee);
        }
        return over <= 0.0 ? 0.0 : over;
    }
}

/** The transient detector shared with SPECTRA | TRANSMORPHIQ: a differential
    envelope. A fast follower (0.5 ms up, 30 ms down) runs ahead of a slow one
    (250 ms) on every hit; how far ahead, past a threshold set by Sensitivity,
    is the transient strength 0..1, held for Hold ms and then let go. */
class TransientDetector
{
public:
    void prepare (double rate) noexcept
    {
        fs = rate;
        fastUp = lim::coefficient (0.0005, rate);
        fastDown = lim::coefficient (0.030, rate);
        slow = lim::coefficient (0.250, rate);
        setHold (15.0);
        reset();
    }

    void reset() noexcept { fastDb = slowDb = -60.0; strength = 0.0; }

    /** 0..100: higher hears smaller hits. */
    void setSensitivity (double percent) noexcept { thresholdDb = 12.0 - 0.08 * std::clamp (percent, 0.0, 100.0); }
    void setHold (double ms) noexcept { holdCoefficient = lim::coefficient ((std::max (ms, 0.0) + 20.0) * 0.001, fs); }

    double process (double level) noexcept
    {
        const auto db = std::max (-60.0, lim::toDb (level));   // silence counts as -60, so a song's start is one hit, not a long one
        fastDb = db + (db > fastDb ? fastUp : fastDown) * (fastDb - db);
        slowDb = db + slow * (slowDb - db);
        const auto raw = std::clamp ((fastDb - slowDb - thresholdDb) / 4.0, 0.0, 1.0);
        strength = std::max (raw, strength * holdCoefficient);
        return strength;
    }

    double differenceDb() const noexcept { return fastDb - slowDb; }
    double value() const noexcept { return strength; }

private:
    double fs = 48000.0, fastUp = 0.0, fastDown = 0.0, slow = 0.0, holdCoefficient = 0.0;
    double fastDb = -120.0, slowDb = -120.0, strength = 0.0, thresholdDb = 8.0;
};

/** Peak detector that holds each peak for a while (longer than half a
    cycle of the lowest frequency it sees) before an exponential release, so
    its output does not ripple with the waveform. */
struct PeakHold
{
    void prepare (double rate, double holdMs, double releaseMs) noexcept
    {
        hold = std::max (1, (int) std::lround (holdMs * 0.001 * rate));
        release = lim::coefficient (releaseMs * 0.001, rate);
        reset();
    }
    void reset() noexcept { peak = 0.0; count = 0; }
    double process (double x) noexcept
    {
        if (x >= peak)
        {
            peak = x;
            count = hold;
        }
        else if (count > 0)
            --count;
        else
            peak = x + release * (peak - x);
        return peak;
    }
    double peak = 0.0, release = 0.0;
    int hold = 1, count = 0;
};

/** Program-dependent release, shared by the multiband and true-peak stages:
    short peaks recover at the fast time, sustained limiting (the average
    reduction over a second, 0 to 2 dB) slides it to the slow time, so a
    dense passage does not pump and a single hit does not leave a hole. */
struct ProgramRelease
{
    void prepare (double rate) noexcept { fs = rate; average = lim::coefficient (1.0, rate); reset(); }
    void reset() noexcept { sustained = 0.0; }
    void setTimes (double fastMs, double slowMs) noexcept { fast = fastMs; slow = slowMs; }

    /** Feed the stage's reduction (dB); returns the one-pole coefficient to release with. */
    double next (double reductionDb) noexcept
    {
        sustained = reductionDb + average * (sustained - reductionDb);
        const auto t = std::clamp (sustained / 2.0, 0.0, 1.0);
        const auto ms = fast + (slow - fast) * t;
        if (std::abs (ms - cachedMs) > 0.05)
        {
            cachedMs = ms;
            cached = lim::coefficient (ms * 0.001, fs);
        }
        return cached;
    }

    double fs = 48000.0, average = 0.0, sustained = 0.0, fast = 30.0, slow = 300.0, cachedMs = -1.0, cached = 0.0;
};

/** Soft clipper on one sample: linear up to (1 - knee) of the threshold, a
    quadratic round-off (slope continuous) and a hard ceiling at the
    threshold. Hard = no knee. Warm = a lower negative side (a little 2nd
    harmonic) with a wider knee. */
struct Clipper
{
    enum class Shape { smooth = 0, hard, warm };

    static double curve (double u, double knee) noexcept
    {
        const auto a = std::abs (u);
        if (a <= 1.0 - knee)
            return u;
        if (knee <= 0.0 || a >= 1.0 + knee)
            return std::copysign (1.0, u);
        // Quintic knee: value, slope and curvature continuous at both ends
        // (slope 1 -> 0 along a smoothstep), so the clipped peaks carry less
        // high-order harmonic energy than a quadratic (slope-only) knee.
        const auto v = (a - 1.0 + knee) / (2.0 * knee);
        const auto v2 = v * v, v4 = v2 * v2;
        return std::copysign (1.0 - knee + 2.0 * knee * (v - 2.5 * v4 + 3.0 * v4 * v - v4 * v2), u);
    }

    /** x through the clipper with threshold `t` (linear). */
    static double process (double x, double t, double knee, Shape shape) noexcept
    {
        switch (shape)
        {
            case Shape::hard: return t * curve (x / t, 0.0);
            case Shape::warm:
            {
                const auto tt = x < 0.0 ? 0.89 * t : t;
                return tt * curve (x / tt, std::min (0.75, knee * 1.5));
            }
            case Shape::smooth:
            default: return t * curve (x / t, knee);
        }
    }
};

/** Look-ahead brickwall limiter on a Left/Right pair (both channels share one
    gain). The output never passes the ceiling:

    1. The gain each sample needs (ceiling over its peak, through an optional
       soft knee below the ceiling) is held at its minimum over the look-ahead
       window, then
    2. released (program dependent, in dB), then
    3. averaged over the same window, so the gain glides down over the
       look-ahead instead of stepping. Every value in that average already
       covers the sample it lands on, so the result never lets it over.

    True-peak detection (setTruePeak): the detector sees a 4x interpolated
    estimate of the peak between samples (TruePeakDetector), for when the
    stage runs below 4x. The detector path is always the same length, so the
    latency does not change with the setting.

    The look-ahead time can move (0.5..5 ms) without changing the latency:
    the gain is delayed by what is left of the 5 ms. Memory is allocated in
    prepare() only. */
class TruePeakLimiter
{
public:
    static constexpr double maxLookaheadMs = 5.0;
    /** Release hold: the reduction is held this long past the window before it
        releases, so it does not ripple between the peaks of low notes. */
    static constexpr double maxHoldMs = 20.0;
    /** In True-peak mode the detector's estimate is raised by 0.1 dB: the
        gain moving inside the look-ahead makes inter-sample peaks the
        detector never saw (measured up to 0.06 dB over by 8x FFT
        interpolation on bright, heavily limited material). */
    static inline const double truePeakMargin = std::pow (10.0, 0.1 / 20.0);

    /** Samples (at the processing rate) the audio is delayed by. A whole
        number of base-rate samples. */
    static int latency (double baseRate, int factor) noexcept
    {
        const auto look = (int) std::ceil (maxLookaheadMs * 0.001 * baseRate) * factor;
        const auto detector = ((TruePeakDetector::delay + factor - 1) / factor) * factor;
        return look + detector;
    }

    void prepare (double baseRate, int factor) noexcept
    {
        rate = baseRate * factor;
        maxWindow = (int) std::ceil (maxLookaheadMs * 0.001 * baseRate) * factor;
        detectorDelay = ((TruePeakDetector::delay + factor - 1) / factor) * factor;
        totalDelay = maxWindow + detectorDelay;
        const auto size = (size_t) (totalDelay + 2);
        for (auto& b : audio)
            b.assign (size, 0.0);
        maxHold = (int) std::ceil (maxHoldMs * 0.001 * rate);
        held.assign ((size_t) (maxWindow + maxHold) + 2, { 0, 1.0 });
        for (auto& a : average)
            a.assign ((size_t) maxWindow + 2, 1.0);
        gainDelay.assign ((size_t) maxWindow + 2, 1.0);
        plainDelay.assign ((size_t) detectorDelay + 2, 0.0);
        tpDelay.assign ((size_t) detectorDelay + 2, 0.0);
        setRelease (40.0, 300.0);
        setWindow (1.5);
        reset();
    }

    void reset() noexcept
    {
        for (auto& b : audio)
            std::fill (b.begin(), b.end(), 0.0);
        for (auto& a : average)
            std::fill (a.begin(), a.end(), 1.0);
        std::fill (gainDelay.begin(), gainDelay.end(), 1.0);
        std::fill (plainDelay.begin(), plainDelay.end(), 0.0);
        std::fill (tpDelay.begin(), tpDelay.end(), 0.0);
        for (auto& d : detectors)
            d.reset();
        head = tail = 0;
        index = 0;
        audioPos = gainPos = plainPos = 0;
        for (size_t k = 0; k < numBoxes; ++k)
        {
            sums[k] = (double) boxes[k];
            positions[k] = 0;
        }
        envelopeDb = fastDb = floorDb = 0.0;
        reductionNow = 0.0;
    }

    void setWindow (double ms) noexcept
    {
        const auto w = std::clamp ((int) std::lround (ms * 0.001 * rate), 1, maxWindow);
        if (w != window)
        {
            window = w;
            // Three cascaded running averages (their lengths add up to the
            // window plus 2) give a bell-shaped (quadratic spline) gain ramp
            // across the look-ahead: its slope is continuous as well as its
            // value, so the gain change carries less sideband energy than a
            // triangular (two average) or linear ramp. Restart at the current gain.
            const auto span = window + (int) numBoxes - 1;
            for (size_t k = 0; k < numBoxes; ++k)
                boxes[k] = std::max (1, (span + (int) k) / (int) numBoxes);
            const auto g = lim::fromDb (-envelopeDb);
            for (size_t k = 0; k < numBoxes; ++k)
            {
                std::fill (average[k].begin(), average[k].end(), g);
                sums[k] = boxes[k] * g;
                positions[k] = 0;
            }
        }
    }

    void setCeiling (double db) noexcept { ceilingDb = db; }
    void setKnee (double db) noexcept { kneeDb = std::clamp (db, 0.0, 6.0); }
    void setTruePeak (bool on) noexcept { truePeak = on; }
    /** Fast: the transient excess's release. Slow: the floor's release (its
        attack is 1.5x slower, at least 50 ms, so it follows the average). */
    void setRelease (double fastMs, double slowMs) noexcept
    {
        fastRelease = lim::coefficient (std::max (1.0, fastMs) * 0.001, rate);
        floorRelease = lim::coefficient (std::max (1.0, slowMs) * 0.001, rate);
        floorAttack = lim::coefficient (std::max (50.0, 1.5 * slowMs) * 0.001, rate);
    }
    void setHold (double ms) noexcept { hold = std::clamp ((int) std::lround (ms * 0.001 * rate), 0, maxHold); }
    void setEnabled (bool on) noexcept { enabled = on; }

    void process (double& left, double& right) noexcept
    {
        // Detector: the interpolated peak, or the plain one delayed to match.
        // Both are delayed to detectorDelay samples (the interpolator lags TruePeakDetector::delay).
        const auto interpolated = std::max (detectors[0].process (left), detectors[1].process (right));
        const auto plain = std::max (std::abs (left), std::abs (right));
        plainDelay[(size_t) plainPos] = plain;
        tpDelay[(size_t) plainPos] = interpolated;
        plainPos = (plainPos + 1) % (detectorDelay + 1);
        const auto extra = detectorDelay - TruePeakDetector::delay;   // 0 below 8x
        const auto level = truePeak ? tpDelay[(size_t) ((plainPos - 1 - extra + 2 * (detectorDelay + 1)) % (detectorDelay + 1))]
                                    : plainDelay[(size_t) plainPos];

        // 1. required gain, held at its minimum over the window (monotonic queue)
        const auto need = enabled ? requiredGain (level * (truePeak ? truePeakMargin : 1.0)) : 1.0;
        const auto cap = (int) held.size();
        while (head != tail && held[(size_t) ((tail - 1 + cap) % cap)].gain >= need)
            tail = (tail - 1 + cap) % cap;
        held[(size_t) tail] = { index, need };
        tail = (tail + 1) % cap;
        while (held[(size_t) head].index <= index - window - hold)
            head = (head + 1) % cap;
        const auto minimum = held[(size_t) head].gain;
        ++index;

        // 2. two-stage release in dB (instant down). A slow floor follows the
        // sustained reduction (smoothed attack, slow release); the transient
        // excess above it releases fast, back down to the floor. Dense
        // material sits on the floor instead of on its loudest peak, and only
        // the small excess moves quickly.
        const auto minDb = -lim::toDb (minimum);   // reduction, positive
        floorDb = minDb > floorDb ? minDb + floorAttack * (floorDb - minDb) : minDb + floorRelease * (floorDb - minDb);
        fastDb = minDb >= fastDb ? minDb : std::max (minDb, minDb + fastRelease * (fastDb - minDb));
        envelopeDb = std::max ({ minDb, fastDb, floorDb });
        fastDb = std::max (fastDb, floorDb);

        // 3. smooth over the window: cascaded running averages
        auto smooth = lim::fromDb (-envelopeDb);
        for (size_t k = 0; k < numBoxes; ++k)
        {
            auto& buf = average[k];
            sums[k] += smooth - buf[(size_t) positions[k]];
            buf[(size_t) positions[k]] = smooth;
            positions[k] = (positions[k] + 1) % boxes[k];
            smooth = sums[k] / boxes[k];
        }
        smooth = std::min (1.0, smooth);
        if ((index & 0x3fff) == 0)
        {
            // Rebuild the running sums now and then (rounding drift).
            for (size_t k = 0; k < numBoxes; ++k)
            {
                double t = 0.0;
                for (int i = 0; i < boxes[k]; ++i)
                    t += average[k][(size_t) i];
                sums[k] = t;
            }
        }

        // The average covers the detector slot (window - 1) samples ago; delay it so it lands on
        // the audio, which waits the whole maximum window.
        const auto lag = maxWindow - window + 1;
        gainDelay[(size_t) gainPos] = smooth;
        const auto readGain = gainDelay[(size_t) ((gainPos - lag + (maxWindow + 2)) % (maxWindow + 2))];
        gainPos = (gainPos + 1) % (maxWindow + 2);

        // Audio: delayed by the detector lag plus the maximum window.
        const auto size = totalDelay + 2;
        audio[0][(size_t) audioPos] = left;
        audio[1][(size_t) audioPos] = right;
        const auto readPos = (audioPos - totalDelay + size) % size;
        audioPos = (audioPos + 1) % size;
        left = audio[0][(size_t) readPos] * readGain;
        right = audio[1][(size_t) readPos] * readGain;
        reductionNow = -lim::toDb (readGain);
    }

    double reductionDb() const noexcept { return reductionNow; }

private:
    double requiredGain (double peak) const noexcept
    {
        if (peak <= 1.0e-9)
            return 1.0;
        const auto x = lim::toDb (peak);
        const auto k = kneeDb;
        double y;
        if (x <= ceilingDb - k)
            y = x;
        else if (k > 0.0 && x < ceilingDb + k)
        {
            const auto t = x - ceilingDb + k;
            y = x - t * t / (4.0 * k);
        }
        else
            y = ceilingDb;
        return std::min (1.0, lim::fromDb (y - x));
    }

    struct Held { long long index; double gain; };

    double rate = 48000.0, ceilingDb = -1.0, kneeDb = 0.0, envelopeDb = 0.0, fastDb = 0.0, floorDb = 0.0, fastRelease = 0.0, floorRelease = 0.0, floorAttack = 0.0, reductionNow = 0.0;
    bool truePeak = true, enabled = true;
    int maxWindow = 1, maxHold = 0, hold = 0, window = 0, detectorDelay = 4, totalDelay = 1;
    int head = 0, tail = 0, audioPos = 0, gainPos = 0, plainPos = 0;
    long long index = 0;
    std::array<std::vector<double>, 2> audio;
    std::vector<Held> held;
    static constexpr size_t numBoxes = 3;
    std::array<int, numBoxes> boxes { 1, 1, 1 }, positions {};
    std::array<double, numBoxes> sums { 1.0, 1.0, 1.0 };
    std::array<std::vector<double>, numBoxes> average;
    std::vector<double> gainDelay, plainDelay, tpDelay;
    std::array<TruePeakDetector, 2> detectors;
};

} // namespace apx::dsp
