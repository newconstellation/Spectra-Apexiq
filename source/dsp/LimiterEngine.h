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

        Colour -> Gain -> Clipper -> Multiband limiter      (process(), oversampled)
        -> down-sampling (the caller) -> True-peak limiter   (processFinal(), base rate)

    - Colour: a BandSaturator from TRANSMORPHIQ (Clean, Tape, Tube, Iron,
      Clip; Drive, Asymmetry, Auto-gain). Clean is its padded clean path.
      Drive 0 is unity level; Auto-gain holds the stage's output at its input
      level (0.3 s RMS match) as Drive goes up, otherwise Drive adds level.
    - Clipper: instant soft clip on Left/Right, for transients only, with a
      quintic knee (value, slope and curvature continuous, so fewer high
      harmonics than a quadratic knee). Its threshold sits 3 dB over the
      ceiling, less Drive, but never below the programme level plus 1.5 dB
      (less a quarter of Drive and the guard). The programme level is the
      peak held 12 ms, then a slow (20 ms up, 300 ms down) follower: it does
      not ripple with the bass waveform, so the threshold does not move at
      audio rate (v0.0.6's per-sample follower did, which modulated whatever
      was clipped and was most of its grit on dense material).
    - Multiband limiter: Linkwitz-Riley bands for detection only; the
      reductions are applied by dynamic shelves/bells (DynamicEq), an exact
      wire at 0 dB. Overshoot share: the stage acts only when the whole mix
      goes over its threshold (ceiling + Threshold, 4 dB knee), and gives that
      overshoot to the bands in proportion to their power against the loudest
      band (times Depth and the band's Amount). Band link pulls the bands'
      reductions together, Stereo link the two channels'. Band detectors hold
      their peak at least half a cycle of the band's low edge, so the gain
      does not ripple with low notes; attack 12/6/3/2 ms per band;
      program-dependent release from Character. Mid/Side: Side offset (dB)
      weighs the Side quieter in the share, so it is limited less.
    - True-peak limiter: look-ahead brickwall at the ceiling (TruePeakLimiter),
      after the down-sampling filter, at the session rate: the filter would
      otherwise lift the peaks the limiter had just set (by up to a dB where
      the clipper added harmonics above the base band). The gain ramp is
      a quadratic-spline bell across the look-ahead (three running averages:
      slope continuous, so the gain change has less sideband energy), and the
      reduction is held 15..5 ms (Character) before it releases. True-peak
      detection uses the same 4x interpolation as the loudness meter's.
    - Transient guard: the TRANSMORPHIQ differential-envelope detector. While
      a hit lasts, the multiband stage holds back (its target drops by up to
      85 %, its attack slows 4x) and the clipper's threshold drops by up to
      1.5 dB, so the short peak is clipped instead of the body being ducked.
      Per band: each band has its own detector for its own hold-back.
    - Mid/Side: Colour and the multiband stage work on Mid and Side; the clipper and the true-peak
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
        double driveDb = 0.0;                    // Gain: after Colour, into the clipper and limiters

        bool colourOn = true;
        Tone tone = Tone::clean;
        double colourDriveDb = 6.0;              // panel 0..18
        double asymmetry = 0.0;                  // -1..+1
        bool colourAutoGain = true;

        bool clipOn = true;
        double clipDriveDb = 1.0;                // 0..12
        double clipKnee = 0.29;                  // where the round-off starts, as a fraction under the threshold (0.02..0.5; 0.29 = 3 dB)
        Clipper::Shape clipShape = Clipper::Shape::smooth;

        bool multibandOn = true;
        double depth = 0.5;                      // 0..1: share of the overshoot the bands take
        double multibandThresholdDb = 0.0;       // relative to the ceiling
        std::array<double, 3> crossovers { 120.0, 1000.0, 6000.0 };
        std::array<double, 4> bandAmount { 1.0, 1.0, 0.8, 0.6 };
        double bandLink = 0.3;                   // 0..1
        int solo = -1;                           // -1, or 0..3: hear one band (monitoring)

        bool truePeakOn = true;
        double lookaheadMs = 4.0;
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
        double sideOffsetDb = 0.0;               // Mid/Side: + weighs the Side quieter in the bands' share
    };

    /** The panel's Colour Drive 0..18 maps to the saturator's -12..+6 dB. */
    static constexpr double colourDriveOffsetDb = -12.0;
    static constexpr double clipHeadroomDb = 3.0, guardClipDb = 1.5;
    static constexpr double bandKneeDb = 4.0;
    /** Per band (Low..High): attack, detector release (ms). Long enough that the
        low bands are not modulated inside one cycle. */
    static constexpr std::array<double, 4> bandAttackMs { 12.0, 6.0, 3.0, 2.0 };
    static constexpr std::array<double, 4> bandDetectorMs { 80.0, 40.0, 20.0, 10.0 };
    /** Per band: how long the detector holds a peak (half a cycle at the
        band's low edge at least, so the reduction does not ripple with it). */
    static constexpr std::array<double, 4> bandHoldMs { 25.0, 10.0, 3.0, 2.0 };
    /** The clipper only takes what sticks out over the programme: its threshold
        never sits below a slow peak follower of the input plus this much
        (less with Drive and the guard), so sustained bass is left to the limiters. */
    static constexpr double clipAllowanceDb = 1.5, clipFollowAttackMs = 20.0, clipFollowReleaseMs = 300.0, clipFollowHoldMs = 12.0;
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
        widePeak.prepare (rate, clipFollowHoldMs, 40.0);
        guardAttack = lim::coefficient (0.002, rate);
        guardRelease = lim::coefficient (0.03, rate);
        followHold = (int) std::lround (clipFollowHoldMs * 0.001 * rate);
        for (size_t b = 0; b < 4; ++b)
        {
            attackBase[b] = lim::coefficient (bandAttackMs[b] * 0.001, rate);
            attackSlow[b] = lim::coefficient (4.0 * bandAttackMs[b] * 0.001, rate);
            for (auto& d : bandPeak[b])
                d.prepare (rate, bandHoldMs[b], bandDetectorMs[b]);
        }
        followAttack = lim::coefficient (clipFollowAttackMs * 0.001, rate);
        followRelease = lim::coefficient (clipFollowReleaseMs * 0.001, rate);
        driveSmooth = lim::coefficient (0.02, rate);
        setSettings (settings);
        reset();
    }

    void reset() noexcept
    {
        colour.reset();
        split.reset();
        eq.reset();
        limiter.reset();
        guard.reset();
        for (auto& d : bandGuards)
            d.reset();
        for (auto& r : bandRelease)
            r.reset();
        for (auto& band : bandPeak)
            for (auto& d : band)
                d.reset();
        widePeak.reset();
        bandGain = {};
        clipGuard = 0.0;
        clipFollow = 0.0;
        followPeak = 0.0;
        followCount = 0;
        drive = lim::fromDb (settings.driveDb);
        colourMakeup = colourMakeupTarget;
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
        // Drive 0 = unity: the saturator is fed (Drive - 12) dB, so without
        // Auto-gain give those 12 dB back after it. Then Drive only adds level
        // by its own amount, and Drive 0 changes nothing but the tone.
        colourMakeupTarget = (! clean && ! s.colourAutoGain) ? lim::fromDb (-colourDriveOffsetDb) : 1.0;
        b.domain = s.midSide ? BandSaturator::Domain::midSide : BandSaturator::Domain::leftRight;
        colour.setSettings (b);

        split.setCrossovers (s.crossovers[0], s.crossovers[1], s.crossovers[2], rate);
        eq.setFrequencies (s.crossovers[0], s.crossovers[1], s.crossovers[2], rate);

        const auto ch = std::clamp (s.character, 0.0, 1.0);
        for (auto& r : bandRelease)
            r.setTimes (80.0 - 50.0 * ch, 400.0 - 250.0 * ch);
        if (s.manualRelease)
            limiter.setRelease (s.releaseMs, s.releaseMs);
        else
            limiter.setRelease (40.0 - 30.0 * ch, 400.0 - 250.0 * ch);
        limiter.setCeiling (s.ceilingDb);
        limiter.setKnee (s.kneeDb);
        limiter.setHold (15.0 - 10.0 * ch);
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
    void snap() noexcept { colour.snap(); drive = lim::fromDb (settings.driveDb); colourMakeup = colourMakeupTarget; }

    void process (float* left, float* right, int numSamples) noexcept
    {
        const auto& s = settings;
        const auto ceiling = lim::fromDb (s.ceilingDb);
        const auto clipKnee = std::clamp (s.clipKnee, 0.02, 0.5);
        const auto sideWeight = s.midSide ? lim::fromDb (-2.0 * s.sideOffsetDb) : 1.0;   // on power
        const auto bandThreshold = s.ceilingDb + s.multibandThresholdDb;

        for (int i = 0; i < numSamples; ++i)
        {
            double l = left[i], r = right != nullptr ? right[i] : left[i];

            // Transient guard (full band, on the input)
            const auto strength = guard.process (std::max (std::abs (l), std::abs (r)));
            const auto amount = s.guardOn ? std::clamp (s.guardAmount, 0.0, 1.0) : 0.0;
            // The guard moves the clip threshold: smoothed (2 ms up, 30 ms down)
            // so the threshold glides instead of stepping under the waveform.
            {
                const auto g = amount * strength;
                clipGuard = g + (g > clipGuard ? guardAttack : guardRelease) * (clipGuard - g);
            }

            // Colour
            {
                auto a = s.midSide ? 0.5 * (l + r) : l, b = s.midSide ? 0.5 * (l - r) : r;
                float fa = (float) a, fb = (float) b;
                colour.process (fa, fb);
                colourMakeup = colourMakeupTarget + driveSmooth * (colourMakeup - colourMakeupTarget);
                fa = (float) (fa * colourMakeup);
                fb = (float) (fb * colourMakeup);
                a = fa; b = fb;
                l = s.midSide ? a + b : a;
                r = s.midSide ? a - b : b;
            }

            // Gain: the drive into the clipper and limiters (20 ms smoothing)
            {
                const auto target = lim::fromDb (s.driveDb);
                drive = target + driveSmooth * (drive - target);
                l *= drive;
                r *= drive;
            }

            // Clipper
            if (s.clipOn)
            {
                const auto x = std::max (std::abs (l), std::abs (r));
                // Programme level: the peak held over 12 ms (longer than a
                // half cycle of low bass, so it does not ripple with the
                // waveform), then a slow follower. A ripple here would move the
                // threshold at audio rate and modulate whatever is clipped.
                if (x >= followPeak)
                {
                    followPeak = x;
                    followCount = followHold;
                }
                else if (followCount > 0)
                    --followCount;
                else
                    followPeak = x + followRelease * (followPeak - x);
                clipFollow = followPeak + (followPeak > clipFollow ? followAttack : followRelease) * (clipFollow - followPeak);
                const auto allowance = std::max (0.0, clipAllowanceDb - 0.25 * s.clipDriveDb - guardClipDb * clipGuard);
                const auto t = std::max (ceiling * lim::fromDb (clipHeadroomDb - s.clipDriveDb - guardClipDb * clipGuard),
                                         clipFollow * lim::fromDb (allowance));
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

                // Overshoot share: the multiband stage only acts when the whole
                // signal (Left/Right, where the peaks are) goes over its
                // threshold, and it gives that overshoot to the bands that
                // cause it, in proportion to their level (power, relative to
                // the loudest band). The loudest band takes the whole
                // overshoot (times Depth and its Amount), quieter ones less, a
                // band far below takes almost none. So a bass hit is turned
                // down in the bass instead of the whole mix ducking, and
                // nothing is touched while the mix stays under the threshold.
                const auto wide = widePeak.process (std::max (std::abs (l), std::abs (r)));
                const auto overDb = s.multibandOn ? lim::overshoot (lim::toDb (wide), bandThreshold, bandKneeDb) : 0.0;
                std::array<std::array<double, 2>, 4> level {};
                double loudest = 1.0e-20;
                for (size_t k = 0; k < 4; ++k)
                    for (size_t c = 0; c < 2; ++c)
                    {
                        const auto e = bandPeak[k][c].process (std::abs (c == 0 ? ba[k] : bb[k]));
                        level[k][c] = e * e * (c == 1 ? sideWeight : 1.0);
                        loudest = std::max (loudest, level[k][c]);
                    }

                std::array<std::array<double, 2>, 4> target {};
                double strongest = 0.0;
                for (size_t k = 0; k < 4; ++k)
                {
                    const auto bandStrength = bandGuards[k].process (std::max (std::abs (ba[k]), std::abs (bb[k])));
                    const auto hold = amount * (s.guardPerBand ? bandStrength : strength);
                    guardBand[k] = hold;
                    for (size_t c = 0; c < 2; ++c)
                    {
                        auto t = s.depth * s.bandAmount[k] * overDb * (level[k][c] / loudest);
                        target[k][c] = t * (1.0 - 0.85 * hold);
                    }
                    // stereo link
                    const auto mx = std::max (target[k][0], target[k][1]);
                    for (auto& t : target[k])
                        t = s.link * mx + (1.0 - s.link) * t;
                    strongest = std::max (strongest, mx);
                }
                // The reductions are applied through the dynamic shelves/bells
                // (no reduction, no change). A solo'd band plays alone, through the split.
                const bool soloing = s.solo >= 0;
                double outA = 0.0, outB = 0.0, before = 0.0, after = 0.0;
                for (size_t k = 0; k < 4; ++k)
                {
                    double bandMax = 0.0;
                    const auto release = bandRelease[k].next (std::max (bandGain[k][0], bandGain[k][1]));
                    for (size_t c = 0; c < 2; ++c)
                    {
                        const auto t = s.bandLink * strongest + (1.0 - s.bandLink) * target[k][c];
                        auto& g = bandGain[k][c];
                        const auto attack = attackBase[k] + (attackSlow[k] - attackBase[k]) * guardBand[k];
                        g = t + (t > g ? attack : release) * (g - t);
                        bandMax = std::max (bandMax, g);
                    }
                    const auto ga = lim::fromDb (-bandGain[k][0]), gb = lim::fromDb (-bandGain[k][1]);
                    if (soloing && s.solo == (int) k)
                    {
                        outA += ba[k] * ga;
                        outB += bb[k] * gb;
                    }
                    before += ba[k] * ba[k] + bb[k] * bb[k];
                    after += ba[k] * ba[k] * ga * ga + bb[k] * bb[k] * gb * gb;
                    meters.band[k] = std::max (meters.band[k], bandMax);
                }
                if (! soloing)
                {
                    outA = eq.process (0, a, { bandGain[0][0], bandGain[1][0], bandGain[2][0], bandGain[3][0] });
                    outB = eq.process (1, b, { bandGain[0][1], bandGain[1][1], bandGain[2][1], bandGain[3][1] });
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

    double rate = 48000.0, guardAttack = 0.0, guardRelease = 0.0, followPeak = 0.0, driveSmooth = 0.0, drive = 1.0, colourMakeup = 1.0, colourMakeupTarget = 1.0, clipGuard = 0.0, clipFollow = 0.0, followAttack = 0.0, followRelease = 0.0;
    std::array<double, 4> attackBase {}, attackSlow {};
    int factor = 1, followHold = 0, followCount = 0;
    Settings settings;
    BandSaturator colour;
    FourBandSplit split;
    DynamicEq eq;
    TruePeakLimiter limiter;
    TransientDetector guard;
    std::array<TransientDetector, 4> bandGuards;
    std::array<ProgramRelease, 4> bandRelease;
    std::array<double, 4> guardBand {};
    std::array<std::array<PeakHold, 2>, 4> bandPeak;
    PeakHold widePeak;
    std::array<std::array<double, 2>, 4> bandGain {};
    Meters meters;
};

} // namespace apx::dsp
