# SPECTRA | APEXIQ

A three-stage mastering limiter: a soft clipper, a four-band limiter and a
true-peak look-ahead limiter in series, with a colour stage in front (Clean,
Tape, Tube, Iron, Clip), transient protection that steers hits to the clipper
instead of ducking the mix, and loudness metering against streaming targets.

Part of the SPECTRA plugin family (HARMONIQ, TRANSMORPHIQ, DYNAMIQ). Design:
the APEXIQ GUI mockup (project files, `mockups/apexiq-mockup.html`).

## Status: test prototype (v0.0.6)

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
Front section is now called Drive. The designed panel from the mockup, presets and A/B come
after the listening round.

![Editor](docs/editor-v0.0.6.png)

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
  never below a slow peak follower of the programme (20 ms up, 300 ms down)
  plus 4 dB (less a quarter of Drive and the guard), so sustained level and
  bass go to the limiters. Knee hard..soft; shapes Smooth, Hard, Warm.
- **Multiband**: four Linkwitz-Riley bands for detection, crossovers
  120 / 1k / 6k by default. A band limits what of it passes over
  **Threshold** (-12..0 dB under the ceiling, default -4; 4 dB knee), scaled
  by Depth and its Amount. The reductions are applied through dynamic
  filters (low shelf, two bells, high shelf) that are a plain wire at 0 dB:
  no reduction, no change, and no bump beside a reduced band (summing or
  subtracting the split's bands phase-rotated limited material and lifted
  its peaks, by ~7 dB in v0.0.1). Attack and detector release per band, Low
  to High: 12/6/3/2 ms and 80/40/20/10 ms; release 80..30 ms fast to
  400..150 ms sustained (Character). Band link, Stereo link, Side depth in
  Mid/Side. Band Solo for listening.
- **True-peak limiter**: look-ahead brickwall at the session rate after the
  down-sampling filter (so the filter cannot lift the peaks again). Look-ahead
  0.5..5 ms, default 4 (the latency stays at 5 ms whatever the setting),
  with a triangular gain ramp across it and a 15..5 ms hold before release;
  knee 0..6 dB; Sample or True-peak detection (4x interpolation, the same as
  the meter). Auto release is two-stage: a slow floor follows the sustained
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
| CPU, one core | 2.4 % | 9.3 % | 18.9 % |
| Latency at 48 kHz | 246 samples | 305 | 310 |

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
