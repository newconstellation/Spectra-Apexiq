# SPECTRA | APEXIQ

A three-stage mastering limiter: a soft clipper, a four-band limiter and a
true-peak look-ahead limiter in series, with a colour stage in front (Clean,
Tape, Tube, Iron, Clip), transient protection that steers hits to the clipper
instead of ducking the mix, and loudness metering against streaming targets.

Part of the SPECTRA plugin family (HARMONIQ, TRANSMORPHIQ, DYNAMIQ). Design:
the APEXIQ GUI mockup (project files, `mockups/apexiq-mockup.html`).

## Status: test prototype (v0.0.1)

The full sound engine with a plain panel that shows every control, for
listening tests. The designed panel from the mockup, presets and A/B come
after the listening round.

![Editor](docs/editor-v0.0.1.png)

### Signal flow

    Input -> [oversampled: Colour -> Clipper -> 4-band limiter] -> down-sample
          -> True-peak limiter -> Final clip -> Delta / Bypass (Match) -> Dither

- **Input** pushes the mix into fixed thresholds (L2 style). **Ceiling**
  (-3..0 dBTP, default -1.0) is the true-peak limit. **Character** (0..100)
  moves both program-dependent release ranges from smooth to aggressive.
- **Colour**: the TRANSMORPHIQ saturator (ADAA 2), Clean by default, Drive
  0..18, Asymmetry, Auto-gain. Stereo or Mid/Side, as Processing.
- **Clipper**: instant soft clip on Left/Right, starting 3 dB over the
  ceiling less Drive (default 1 dB, so 2 dB over). Knee hard..soft; shapes
  Smooth, Hard, Warm (slightly asymmetric).
- **Multiband**: four Linkwitz-Riley bands (they add back flat), crossovers
  120 / 1k / 6k by default. A band limits what of it passes 4 dB under the
  ceiling (6 dB knee), scaled by Depth and its Amount. 2 ms attack; release
  60..20 ms fast to 500..120 ms sustained (Character). Band link, Stereo link,
  Side depth in Mid/Side. Band Solo for listening.
- **True-peak limiter**: look-ahead brickwall at the session rate after the
  down-sampling filter (so the filter cannot lift the peaks again). Look-ahead
  0.5..5 ms (the latency stays at 5 ms whatever the setting), knee 0..6 dB,
  Sample or True-peak detection (4x interpolation, the same as the meter),
  Auto release (25..5 ms to 300..60 ms with Character) or Manual.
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
| CPU, one core | 2.3 % | 8.5 % | 16.7 % |
| Latency at 48 kHz | 246 samples | 305 | 310 |

On the jazz reference (crest 20.8 dB) at Input +10: -13.9 LUFS integrated,
true peak -1.00 dBTP, no overs, range 10.7 LU (input 10.7). On the mastered
rock reference at +3: -10.0 LUFS, -1.00 dBTP, no overs.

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
