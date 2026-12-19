#pragma once

#include "BandSaturator.h"
#include "Crossover.h"
#include "Stages.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace apx::dsp
{

/** The wet path of SPECTRA | APEXIQ on a Left/Right pair, at the processing
    (oversampled) rate:

        Colour -> Clipper -> Multiband limiter      (process(), oversampled)
        -> down-sampling (the caller) -> True-peak limiter   (processFinal(), base rate)

    - Colour: a BandSaturator from TRANSMORPHIQ (Clean, Tape, Tube, Iron,
      Clip; Drive, Asymmetry, Auto-gain). Clean is its padded clean path.
    - Clipper: instant soft clip on Left/Right. Its threshold sits 3 dB over
      the ceiling, less Drive, so at Drive 0 it only touches peaks the
      limiters would have to catch hardest.
    - Multiband limiter: four Linkwitz-Riley bands (phase matched, so they
      add back flat). Each band limits what of it passes 4 dB under the
      ceiling (6 dB soft knee), scaled by Depth and the band's Amount; Band link pulls the
      bands' reductions together, Stereo link the two channels'. Fast attack
      (2 ms), program-dependent release from Character.
    - True-peak limiter: look-ahead brickwall at the ceiling (TruePeakLimiter),
      after the down-sampling filter, at the session rate: the filter would
      otherwise lift the peaks the limiter had just set (by up to a dB where
      the clipper added harmonics above the base band). True-peak detection
      uses the same 4x interpolation as the loudness meter's true-peak.
    - Transient guard: the TRANSMORPHIQ differential-envelope detector. While
      a hit lasts, the multiband stage holds back (its target drops by up to
      85 %, its attack slows 4x) and the clipper's threshold drops by up to
      1.5 dB, so the short peak is clipped instead of the body being ducked.
      Per band: each band has its own detector for its own hold-back.
    - Mid/Side: Colour and the multiband stage work on Mid and Side (Side
      depth scales the Side's reduction); the clipper and the true-peak
      limiter always work on Left/Right, where the peaks are.
    - Character (0..1) moves both release ranges, smooth (long) to
      aggressive (short).

    Plain C++, no allocation after prepare(). Not thread safe: run on the
    audio thread. */
class LimiterEngine
{
public:
    enum class Tone { clean = 0, tape, tube, iron, clip };

    struct Settings
    {
        double ceilingDb = -1.0;
        double character = 0.4;                  // 0..1

        bool colourOn = true;
        Tone tone = Tone::clean;
        double colourDriveDb = 6.0;              // panel 0..18
        double asymmetry = 0.0;                  // -1..+1
        bool colourAutoGain = true;

        bool clipOn = true;
        double clipDriveDb = 1.0;                // 0..12
        double clipKnee = 0.6;                   // 0..1
        Clipper::Shape clipShape = Clipper::Shape::smooth;

        bool multibandOn = true;
        double depth = 0.6;                      // 0..1
        std::array<double, 3> crossovers { 120.0, 1000.0, 6000.0 };
        std::array<double, 4> bandAmount { 1.0, 1.0, 0.8, 0.6 };
        double bandLink = 0.3;                   // 0..1
        int solo = -1;                           // -1, or 0..3: hear one band (monitoring)

        bool truePeakOn = true;
        double lookaheadMs = 1.5;
        double kneeDb = 1.0;
        bool truePeakDetect = true;
        bool manualRelease = false;
        double releaseMs = 120.0;

        bool guardOn = true;
        double guardAmount = 0.55;               // 0..1
        double sensitivity = 50.0;               // 0..100
        double holdMs = 15.0;
        bool guardPerBand = false;

        bool midSide = false;
        double link = 1.0;                       // 0..1
        double sideDepth = 1.0;                  // 0..1
    };

    /** The panel's Colour Drive 0..18 maps to the saturator's -12..+6 dB. */
    static constexpr double colourDriveOffsetDb = -12.0;
    static constexpr double clipHeadroomDb = 3.0, guardClipDb = 1.5;
    static constexpr double bandThresholdDb = -4.0;   // relative to the ceiling
    static constexpr double bandKneeDb = 6.0, bandAttackMs = 2.0;
    /** Base-rate samples the engine delays the signal by (both parts). */
    static int latency (double baseRate, int factor) noexcept
    {
        return BandSaturator::latency (factor) + TruePeakLimiter::latency (baseRate, 1);
    }

    void prepare (double baseRate, int oversamplingFactor) noexcept
    {
        factor = std::max (1, oversamplingFactor);
        rate = baseRate * factor;
        colour.prepare (rate, factor, BandSaturator::AntiAlias::adaa2);
        limiter.prepare (baseRate, 1);
        guard.prepare (rate);
        for (auto& d : bandGuards)
            d.prepare (rate);
        for (auto& r : bandRelease)
            r.prepare (rate);
        guardSmooth = lim::coefficient (0.0005, rate);
        attackBase = lim::coefficient (bandAttackMs * 0.001, rate);
        attackSlow = lim::coefficient (4.0 * bandAttackMs * 0.001, rate);
        for (int b = 0; b < 4; ++b)
            detectorRelease[(size_t) b] = lim::coefficient (std::array<double, 4> { 0.030, 0.010, 0.005, 0.003 }[(size_t) b], rate);
        setSettings (settings);
        reset();
    }

    void reset() noexcept
    {
        colour.reset();
        split.reset();
        limiter.reset();
        guard.reset();
        for (auto& d : bandGuards)
            d.reset();
        for (auto& r : bandRelease)
            r.reset();
        bandEnv = {};
        bandGain = {};
        clipGuard = 0.0;
        clearMeters();
    }

    void setSettings (const Settings& s) noexcept
    {
        settings = s;
        BandSaturator::Settings b;
        const bool clean = ! s.colourOn || s.tone == Tone::clean;
        b.character = static_cast<BandSaturator::Character> (clean ? 0 : static_cast<int> (s.tone) - 1);
        b.driveDb = s.colourDriveDb + colourDriveOffsetDb;
        b.asymmetry = s.asymmetry;
        b.mix = clean ? 0.0 : 1.0;
        b.autoGain = s.colourAutoGain;
        b.domain = s.midSide ? BandSaturator::Domain::midSide : BandSaturator::Domain::leftRight;
        colour.setSettings (b);

        split.setCrossovers (s.crossovers[0], s.crossovers[1], s.crossovers[2], rate);

        const auto ch = std::clamp (s.character, 0.0, 1.0);
        for (auto& r : bandRelease)
            r.setTimes (60.0 - 40.0 * ch, 500.0 - 380.0 * ch);
        if (s.manualRelease)
            limiter.setRelease (s.releaseMs, s.releaseMs);
        else
            limiter.setRelease (25.0 - 20.0 * ch, 300.0 - 240.0 * ch);
        limiter.setCeiling (s.ceilingDb);
        limiter.setKnee (s.kneeDb);
        limiter.setWindow (s.lookaheadMs);
        limiter.setTruePeak (s.truePeakDetect);
        limiter.setEnabled (s.truePeakOn);

        guard.setSensitivity (s.sensitivity);
        guard.setHold (s.holdMs);
        for (auto& d : bandGuards)
        {
            d.setSensitivity (s.sensitivity);
            d.setHold (s.holdMs);
        }
    }

    /** Jumps smoothed values to their targets (after prepare or a preset load). */
    void snap() noexcept { colour.snap(); }

    void process (float* left, float* right, int numSamples) noexcept
    {
        const auto& s = settings;
        const auto ceiling = lim::fromDb (s.ceilingDb);
        const auto clipKnee = 0.05 + 0.45 * std::clamp (s.clipKnee, 0.0, 1.0);
        const auto bandThreshold = s.ceilingDb + bandThresholdDb;

        for (int i = 0; i < numSamples; ++i)
        {
            double l = left[i], r = right != nullptr ? right[i] : left[i];

            // Transient guard (full band, on the input)
            const auto strength = guard.process (std::max (std::abs (l), std::abs (r)));
            const auto amount = s.guardOn ? std::clamp (s.guardAmount, 0.0, 1.0) : 0.0;
            clipGuard = amount * strength + guardSmooth * (clipGuard - amount * strength);

            // Colour
            {
                auto a = s.midSide ? 0.5 * (l + r) : l, b = s.midSide ? 0.5 * (l - r) : r;
                float fa = (float) a, fb = (float) b;
                colour.process (fa, fb);
                a = fa; b = fb;
                l = s.midSide ? a + b : a;
                r = s.midSide ? a - b : b;
            }

            // Clipper
            if (s.clipOn)
            {
                const auto t = ceiling * lim::fromDb (clipHeadroomDb - s.clipDriveDb - guardClipDb * clipGuard);
                const auto cl = Clipper::process (l, t, clipKnee, s.clipShape);
                const auto cr = Clipper::process (r, t, clipKnee, s.clipShape);
                const auto over = std::max (std::abs (l) > 1.0e-9 ? std::abs (l) / std::max (std::abs (cl), 1.0e-9) : 1.0,
                                            std::abs (r) > 1.0e-9 ? std::abs (r) / std::max (std::abs (cr), 1.0e-9) : 1.0);
                meters.clip = std::max (meters.clip, lim::toDb (over));
                l = cl;
                r = cr;
            }

            // Multiband limiter (or the solo'd band through the split, for listening)
            if (s.multibandOn || s.solo >= 0)
            {
                const auto a = s.midSide ? 0.5 * (l + r) : l, b = s.midSide ? 0.5 * (l - r) : r;
                std::array<double, 4> ba, bb;
                split.process (0, a, ba);
                split.process (1, b, bb);

                std::array<std::array<double, 2>, 4> target {};
                double strongest = 0.0;
                for (size_t k = 0; k < 4; ++k)
                {
                    const auto bandStrength = bandGuards[k].process (std::max (std::abs (ba[k]), std::abs (bb[k])));
                    const auto hold = amount * (s.guardPerBand ? bandStrength : strength);
                    guardBand[k] = hold;
                    for (size_t c = 0; c < 2; ++c)
                    {
                        const auto x = std::abs (c == 0 ? ba[k] : bb[k]);
                        auto& env = bandEnv[k][c];
                        env = std::max (x, env * detectorRelease[k]);
                        auto t = s.multibandOn ? s.depth * s.bandAmount[k] * lim::overshoot (lim::toDb (env), bandThreshold, bandKneeDb) : 0.0;
                        if (s.midSide && c == 1)
                            t *= std::clamp (s.sideDepth, 0.0, 1.0);
                        target[k][c] = t * (1.0 - 0.85 * hold);
                    }
                    // stereo link
                    const auto mx = std::max (target[k][0], target[k][1]);
                    for (auto& t : target[k])
                        t = s.link * mx + (1.0 - s.link) * t;
                    strongest = std::max (strongest, mx);
                }
                double outA = 0.0, outB = 0.0, before = 0.0, after = 0.0;
                for (size_t k = 0; k < 4; ++k)
                {
                    double bandMax = 0.0;
                    const auto release = bandRelease[k].next (std::max (bandGain[k][0], bandGain[k][1]));
                    for (size_t c = 0; c < 2; ++c)
                    {
                        const auto t = s.bandLink * strongest + (1.0 - s.bandLink) * target[k][c];
                        auto& g = bandGain[k][c];
                        const auto attack = attackBase + (attackSlow - attackBase) * guardBand[k];
                        g = t + (t > g ? attack : release) * (g - t);
                        bandMax = std::max (bandMax, g);
                    }
                    const auto ga = lim::fromDb (-bandGain[k][0]), gb = lim::fromDb (-bandGain[k][1]);
                    if (s.solo < 0 || s.solo == (int) k)
                    {
                        outA += ba[k] * ga;
                        outB += bb[k] * gb;
                    }
                    before += ba[k] * ba[k] + bb[k] * bb[k];
                    after += ba[k] * ba[k] * ga * ga + bb[k] * bb[k] * gb * gb;
                    meters.band[k] = std::max (meters.band[k], bandMax);
                }
                meters.multiband = std::max (meters.multiband, before > 1.0e-12 ? 10.0 * std::log10 (before / std::max (after, 1.0e-30)) : 0.0);
                l = s.midSide ? outA + outB : outA;
                r = s.midSide ? outA - outB : outB;
            }

            meters.guard = std::max (meters.guard, amount * strength);

            left[i] = (float) l;
            if (right != nullptr)
                right[i] = (float) r;
        }
    }

    /** The true-peak limiter, at the base rate after the down-sampling
        filter. Always runs: it carries the look-ahead delay. */
    void processFinal (float* left, float* right, int numSamples) noexcept
    {
        for (int i = 0; i < numSamples; ++i)
        {
            double l = left[i], r = right != nullptr ? right[i] : left[i];
            limiter.process (l, r);
            meters.truePeak = std::max (meters.truePeak, limiter.reductionDb());
            left[i] = (float) l;
            if (right != nullptr)
                right[i] = (float) r;
        }
    }

    struct Meters
    {
        double clip = 0.0, multiband = 0.0, truePeak = 0.0;   // dB, largest since the last take
        std::array<double, 4> band {};
        double guard = 0.0;                                   // 0..1
    };

    Meters takeMeters() noexcept
    {
        const auto m = meters;
        clearMeters();
        return m;
    }

    const Settings& getSettings() const noexcept { return settings; }

private:
    void clearMeters() noexcept { meters = {}; }

    double rate = 48000.0, guardSmooth = 0.0, attackBase = 0.0, attackSlow = 0.0, clipGuard = 0.0;
    int factor = 1;
    Settings settings;
    BandSaturator colour;
    FourBandSplit split;
    TruePeakLimiter limiter;
    TransientDetector guard;
    std::array<TransientDetector, 4> bandGuards;
    std::array<ProgramRelease, 4> bandRelease;
    std::array<double, 4> detectorRelease {}, guardBand {};
    std::array<std::array<double, 2>, 4> bandEnv {}, bandGain {};
    Meters meters;
};

} // namespace apx::dsp
