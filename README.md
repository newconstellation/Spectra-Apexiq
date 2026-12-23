# SPECTRA | APEXIQ

A three-stage mastering limiter: a soft clipper, a four-band limiter and a
true-peak look-ahead limiter in series, with a colour stage in front (Clean,
Tape, Tube, Iron, Clip), transient protection that steers hits to the clipper
instead of ducking the mix, and loudness metering against streaming targets.

Part of the SPECTRA plugin family (HARMONIQ, TRANSMORPHIQ, DYNAMIQ). Design:
the APEXIQ GUI mockup (project files, `mockups/apexiq-mockup.html`).

## Status: test prototype (v0.0.7)

The full sound engine with a plain panel that shows every control, for
listening tests. v0.0.2 answers the first listen: cleaner true-peak and
multiband timing, a transient-only clipper, a level + gain-reduction history,
OVER lights and zoned level meters, and knobs that no longer move when a
trackpad or Magic Mouse is brushed. v0.0.3 splits Input into a trim
before Colour and a Gain knob that drives the limiters. v0.0.4: Colour at
Drive 0 no longer drops 12 dB with Auto-gain off. v0.0.5: Multiband
Threshold knob and a dynamic-filter gain path, so the multiband can take
over from the true-peak stage without lifting peaks. v0.0.6: dB scales on
the IN/OUT and gain-reduction meters, a Radar view for the loudness panel
(short-term loudness, one turn a minute, rings around the target), and the
Front section is now called Drive. v0.0.7 is a DSP audit for smooth,
transparent limiting (see "v0.0.7 audit" below), the Prism meter's loudness
radar, LED IN/OUT meters with per-channel peak hold, Side offset in dB, and
controls that do nothing in the current setup greyed out. The designed panel from the mockup, presets and A/B come
after the listening round.

![Editor](docs/editor-v0.0.7.png)

### Signal flow

    Input trim -> [oversampled: Colour -> Gain -> Clipper -> 4-band limiter] -> down-sample
          -> True-peak limiter -> Final clip -> Delta / Bypass (Match) -> Dither

- **Input trim** (-12..+12 dB) sets the level into Colour. **Gain**
  (0..+30 dB, after Colour) pushes the mix into the clipper and limiters'
  fixed thresholds (L2 style), so loudness and saturation are set apart. **Ceiling**
  (-3..0 dBTP, default -1.0) is the true-peak limit. **Character** (0..100)
  moves both program-dependent release ranges from smooth to aggressive.
- **Colour**: the TRANSMORPHIQ saturator (ADAA 2), Clean by default, Drive
  0..18 (0 = unity level), Asymmetry, Auto-gain (holds the stage's output
  at its input level as Drive rises; off, Drive adds its own dB). Stereo or Mid/Side, as Processing.
- **Clipper**: instant soft clip on Left/Right, for transients only. It
  starts 3 dB over the ceiling less Drive (default 1 dB, so 2 dB over), but
  never below the programme level (peak held 12 ms, then 20 ms up / 300 ms
  down) plus 1.5 dB (less a quarter of Drive and the guard), so sustained
  level and bass go to the limiters. Knee 0.5..6 dB (where the round-off
  starts under the threshold, default 3; quintic, smooth to the curvature);
  shapes Smooth, Hard, Warm.
- **Multiband**: four Linkwitz-Riley bands for detection, crossovers
  120 / 1k / 6k by default. The stage acts only when the whole mix goes over
  **Threshold** (-12..0 dB re the ceiling, default 0; 4 dB knee), and gives
  that overshoot to the bands in proportion to their level against the
  loudest band, times **Depth** (default 50 %) and the band's Amount: a bass
  hit is turned down in the bass, the rest is left alone. The reductions are applied through dynamic
  filters (low shelf, two bells, high shelf) that are a plain wire at 0 dB:
  no reduction, no change, and no bump beside a reduced band (summing or
  subtracting the split's bands phase-rotated limited material and lifted
  its peaks, by ~7 dB in v0.0.1). Attack per band, Low to High: 12/6/3/2 ms;
  detectors hold a peak 25/10/3/2 ms (half a cycle at the band's low edge, so
  no ripple), release 80/40/20/10 ms; gain release 80..30 ms fast to
  400..150 ms sustained (Character). Band link, Stereo link. **Side offset**
  (Mid/Side only, -12..+12 dB, 0 = Side treated like Mid): positive counts the
  Side that many dB quieter, so it takes less reduction and the width holds.
  Band Solo for listening.
- **True-peak limiter**: look-ahead brickwall at the session rate after the
  down-sampling filter (so the filter cannot lift the peaks again). Look-ahead
  0.5..5 ms, default 4 (the latency stays at 5 ms whatever the setting),
  with a bell-shaped (three running averages) gain ramp across it and a 15..5 ms hold before release;
  knee 0..6 dB; Sample or True-peak detection (8x interpolation, 24 taps per phase, the
  same as the meter, plus a 0.1 dB margin in the limiter). Auto release is two-stage: a slow floor follows the sustained
  reduction (400..150 ms with Character) and only the transient excess above
  it releases fast (40..10 ms). Manual sets one time for both.
- **Transient guard**: the TRANSMORPHIQ differential-envelope detector. On a
  hit the multiband stage holds back (target down by up to 85 %, attack 4x
  slower) and the clipper's threshold drops by up to 1.5 dB. Full band or per
  band. Amount, Sensitivity, Hold.
- **Delivery**: momentary, short-term and integrated LUFS (BS.1770-4, gated),
  loudness range, true-peak max, PLR and overs, read against a target:
  Streaming -14, Apple -16, Broadcast -23, Club -8, Custom (-24..-6) or Off.
  **Match** plays Bypass at the processed loudness (measured over 3 s,
  frozen while bypassed). **Delta** plays only what the chain removed. Dither
  24 or 16 bit with Flat, Light or Strong noise shaping.
- **Oversampling** 1x/2x/4x/8x around Colour, Clipper and Multiband;
  default 4x.

### Measurements (Linux container, x86)

| | 1x | 4x | 8x |
|---|---|---|---|
| CPU, one core | 3.1 % | 11 % | 16 % |
| Latency at 48 kHz | 254 samples | 313 | 318 |

THD of a 60 Hz sine pushed over the ceiling, defaults: v0.0.1 6.6 % (+3 dB),
20 % (+6), 35 % (+10); v0.0.2 0.08 %, 0.09 %, 0.11 %.

Loudness at defaults (integrated, every render -1.00 dBTP, no overs):

| | v0.0.1 | v0.0.2 |
|---|---|---|
| Jazz reference, Gain +10 | -13.9 LUFS | -13.8 LUFS |
| Jazz reference, Gain +14 | | -10.6 LUFS |
| Mastered rock (-10.3 LUFS raw), Gain +3 | -10.0 LUFS | -7.7 LUFS |
| Mastered rock, Gain +6 | | -7.6 LUFS (-6.8 with Clipper Drive 12) |

Past the clean level of dense material, more Input mostly adds reduction;
Clipper Drive and Character are the louder (dirtier) routes.

### v0.0.7 audit: smooth and transparent

Measured on the jazz and rock references: the output against the input
after fitting a gain per 1/3-octave band every 10 ms (so level and tone
changes do not count, only what the limiting adds: distortion,
intermodulation, fast gain wobble), compared at equal loudness.

What made v0.0.6 crunchy, and what changed:

1. **Clipper threshold moved at audio rate.** Its programme follower tracked
   the waveform sample by sample, so on bass-heavy material the threshold
   wobbled with every cycle and modulated whatever was clipped. That was most
   of the top-end grit on dense material (+8..11 dB of distortion above
   6 kHz). Now the follower sees the peak held 12 ms, and the guard's
   threshold drop glides (2 ms in, 30 ms out) instead of stepping in 0.5 ms.
2. **Clip knee was only slope-continuous** (quadratic). Now quintic: value,
   slope and curvature continuous, fewer high harmonics from the same clip.
3. **Multiband limited sustained level, not overshoot.** Each band was
   compared with its own threshold 4 dB under the ceiling, so on dense mixes
   it held several dB of reduction all the time: quieter output and its own
   modulation. It now acts only when the mix goes over, on the band that
   causes it, and its detectors no longer ripple with low notes.
4. **True-peak gain ramp** was triangular (kinked); now a smooth bell.
5. **True peaks got past the ceiling** (found by the independent audit):
   the 4x / 8-tap true-peak estimator read 2-4 dB low at 18-20 kHz, so bright
   material reached -0.47 dBTP against a -1.0 ceiling (by 8x FFT
   interpolation), and the meter, sharing the estimator, hid it. Now 8x with
   24 taps per phase (within 0.1 dB to 20 kHz) and a 0.1 dB margin: -1.04 to
   -1.10 dBTP on the references. Costs 8 samples of latency.

Checked and fine as it was: oversampling filters (linear-phase FIR; 1x to
8x measure the same on these references), the final safety clip (never
engages at defaults), look-ahead, hold and release times (at equal
loudness they change little), Gain smoothing (20 ms).

Distortion (dB under the output, lower is cleaner) against loudness:

| | v0.0.6 | v0.0.7 |
|---|---|---|
| Rock at -7.6 LUFS | -34.3 | -39.1 |
| Rock, Gain +12 | -30.1 (-7.2 LUFS) | -35.0 (-7.5 LUFS) |
| Jazz at -13 LUFS | -35.8 | -36.4 |
| Jazz, Gain +14 | -29.1 (-10.7 LUFS) | -30.9 (-11.3 LUFS) |

v0.0.7 gives up a few tenths of a LU at the very top (the clipper does
less), for about 5 dB less distortion on dense material. Clipper Drive
gets the old, louder behaviour back.

## Build

    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSH_COPY_PLUGIN=ON
    cmake --build build
    ctest --test-dir build

`apx_render in.raw [out.raw] [id=value ...]` renders 48 kHz stereo
interleaved float32 offline and prints level, crest, loudness, true peak and
each stage's gain reduction. `SH_SNAPSHOT=file.png` on `apx_plugin_tests`
writes a picture of the panel.

Identity: plugin code `Apx1`, manufacturer `Sptr`, bundle
`com.spectra.apexiq`.

## Installer (macOS)

Every merge to `main` builds an installer for the AU and VST3 (universal, into
`/Library/Audio/Plug-Ins/`), under Artifacts on the workflow run's page. A tag
like `v1.0.0` also publishes it as a GitHub Release. Both are signed and
notarized once the signing secret is set up: see
[packaging/README.md](packaging/README.md).

To build one on your own Mac: `packaging/build_installer.sh`.

The version comes from `project()` in `CMakeLists.txt`. Raise it (at least the
last number) for every build you install for testing: macOS and DAWs cache Audio
Units by version, and can keep loading an older copy otherwise.
