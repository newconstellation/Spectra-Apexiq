#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace apx
{

/** Parameter IDs are permanent once a build is out: saved sessions and
    automation refer to them. Add new ones; never rename or reuse. They
    match the mockup (mockups/apexiq-mockup.html). */
namespace ids
{
    // Front
    inline constexpr auto inputGain = "in_gain";   // trim before Colour
    inline constexpr auto gain      = "gain";      // drive into the clipper and limiters
    inline constexpr auto ceiling   = "ceiling";
    inline constexpr auto character = "character";

    // Colour
    inline constexpr auto colourOn       = "col_on";
    inline constexpr auto colourTone     = "col_char";
    inline constexpr auto colourDrive    = "col_drive";
    inline constexpr auto colourAsym     = "col_asym";
    inline constexpr auto colourAutoGain = "col_ag";

    // Clipper
    inline constexpr auto clipOn    = "clip_on";
    inline constexpr auto clipDrive = "clip_drive";
    inline constexpr auto clipKnee  = "clip_knee";
    inline constexpr auto clipShape = "clip_shape";

    // Multiband
    inline constexpr auto mbOn    = "mb_on";
    inline constexpr auto mbDepth = "mb_depth";
    inline constexpr auto mbThreshold = "mb_thr";   // dB relative to the ceiling
    inline constexpr auto mbX1    = "mb_x1";
    inline constexpr auto mbX2    = "mb_x2";
    inline constexpr auto mbX3    = "mb_x3";
    inline constexpr auto mbAmount0 = "mb_a0";
    inline constexpr auto mbAmount1 = "mb_a1";
    inline constexpr auto mbAmount2 = "mb_a2";
    inline constexpr auto mbAmount3 = "mb_a3";
    inline constexpr auto mbLink  = "mb_link";
    inline constexpr auto mbSolo  = "mb_solo";   // monitoring

    // True-peak
    inline constexpr auto tpOn       = "tp_on";
    inline constexpr auto lookahead  = "tp_look";
    inline constexpr auto tpKnee     = "tp_knee";
    inline constexpr auto tpDetect   = "tp_isp";
    inline constexpr auto tpRelMode  = "tp_relmode";
    inline constexpr auto tpRelease  = "tp_rel";
    inline constexpr auto safetyClip = "tp_safe";

    // Transient guard
    inline constexpr auto guardOn    = "tr_on";
    inline constexpr auto guardAmount = "tr_amt";
    inline constexpr auto guardSens  = "tr_sens";
    inline constexpr auto guardHold  = "tr_hold";
    inline constexpr auto guardFocus = "tr_focus";

    // Stereo
    inline constexpr auto processing = "proc";
    inline constexpr auto link       = "link";
    inline constexpr auto sideOffset = "side_ofs";   // dB, Mid/Side only

    // Delivery
    inline constexpr auto target     = "target";
    inline constexpr auto customLufs = "cust_lufs";
    inline constexpr auto dither     = "dither";
    inline constexpr auto noiseShape = "nshape";
    inline constexpr auto match      = "match";
    inline constexpr auto delta      = "delta";      // monitoring

    inline constexpr auto oversampling = "os";
    inline constexpr auto bypass       = "bypass";
}

/** Loudness targets, in the order of the Target choice. */
struct LoudnessTarget { const char* name; double lufs; };   // lufs: NaN = custom, -inf = none
inline constexpr int numTargets = 6;
const LoudnessTarget& loudnessTarget (int index);

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

} // namespace apx
