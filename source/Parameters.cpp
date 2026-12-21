#include "Parameters.h"

#include <limits>

namespace apx
{

namespace
{
    using namespace juce;

    constexpr int version = 1;

    ParameterID pid (const String& id) { return ParameterID { id, version }; }

    NormalisableRange<float> skewed (float min, float max, float centre, float interval = 0.0f)
    {
        NormalisableRange<float> range (min, max, interval);
        range.setSkewForCentre (centre);
        return range;
    }

    AudioParameterFloatAttributes withText (const String& label, std::function<String (float)> text)
    {
        return AudioParameterFloatAttributes().withLabel (label)
            .withStringFromValueFunction ([text] (float v, int) { return text (v); });
    }

    AudioParameterFloatAttributes db() { return withText ("dB", [] (float v) { return String (v, 1); }); }
    AudioParameterFloatAttributes ms() { return withText ("ms", [] (float v) { return String (v, v < 10.0f ? 1 : 0); }); }
    AudioParameterFloatAttributes hz() { return withText ("Hz", [] (float v) { return String (roundToInt (v)); }); }
    AudioParameterFloatAttributes percent() { return withText ("%", [] (float v) { return String (roundToInt (v)); }); }
    AudioParameterFloatAttributes signedDb() { return withText ("dB", [] (float v) { return (v > 0.05f ? "+" : "") + String (v, 1); }); }


    std::unique_ptr<RangedAudioParameter> fl (const char* id, const String& name, NormalisableRange<float> r, float def,
                                              AudioParameterFloatAttributes a)
    {
        return std::make_unique<AudioParameterFloat> (pid (id), name, r, def, a);
    }
    std::unique_ptr<RangedAudioParameter> on (const char* id, const String& name, bool def)
    {
        return std::make_unique<AudioParameterBool> (pid (id), name, def);
    }
    std::unique_ptr<RangedAudioParameter> ch (const char* id, const String& name, StringArray items, int def)
    {
        return std::make_unique<AudioParameterChoice> (pid (id), name, items, def);
    }

    const LoudnessTarget targets[numTargets] {
        { "Streaming", -14.0 }, { "Apple", -16.0 }, { "Broadcast", -23.0 }, { "Club", -8.0 },
        { "Custom", std::numeric_limits<double>::quiet_NaN() }, { "Off", -std::numeric_limits<double>::infinity() },
    };
}

const LoudnessTarget& loudnessTarget (int index) { return targets[jlimit (0, numTargets - 1, index)]; }

AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    AudioProcessorValueTreeState::ParameterLayout layout;

    {
        auto g = std::make_unique<AudioProcessorParameterGroup> ("front", "Drive", " | ");
        // Continuous so 0 is exact.
        g->addChild (fl (ids::inputGain, "Input", NormalisableRange<float> (-12.0f, 12.0f), 0.0f, signedDb()));
        g->addChild (fl (ids::gain, "Gain", NormalisableRange<float> (0.0f, 30.0f), 0.0f, signedDb()));
        g->addChild (fl (ids::ceiling, "Ceiling", NormalisableRange<float> (-3.0f, 0.0f, 0.1f), -1.0f,
                         withText ("dBTP", [] (float v) { return String (v, 1); })));
        g->addChild (fl (ids::character, "Character", NormalisableRange<float> (0.0f, 100.0f), 40.0f,
                         withText ("", [] (float v)
                         {
                             const auto n = v < 25.0f ? "Smooth" : v < 60.0f ? "Balanced" : v < 85.0f ? "Firm" : "Aggressive";
                             return String (n) + " " + String (roundToInt (v));
                         })));
        layout.add (std::move (g));
    }
    {
        auto g = std::make_unique<AudioProcessorParameterGroup> ("col", "Colour", " | ");
        g->addChild (on (ids::colourOn, "Colour On", true));
        g->addChild (ch (ids::colourTone, "Colour Tone", { "Clean", "Tape", "Tube", "Iron", "Clip" }, 0));
        g->addChild (fl (ids::colourDrive, "Colour Drive", NormalisableRange<float> (0.0f, 18.0f), 6.0f, db()));
        g->addChild (fl (ids::colourAsym, "Colour Asymmetry", NormalisableRange<float> (-100.0f, 100.0f), 0.0f,
                         withText ("%", [] (float v) { const auto r = roundToInt (v); return (r > 0 ? "+" : "") + String (r); })));
        g->addChild (on (ids::colourAutoGain, "Colour Auto-gain", true));
        layout.add (std::move (g));
    }
    {
        auto g = std::make_unique<AudioProcessorParameterGroup> ("clip", "Clipper", " | ");
        g->addChild (on (ids::clipOn, "Clipper On", true));
        g->addChild (fl (ids::clipDrive, "Clip Drive", NormalisableRange<float> (0.0f, 12.0f), 1.0f, db()));
        // How far under the clip threshold the round-off starts (dB).
        g->addChild (fl (ids::clipKnee, "Clip Knee", NormalisableRange<float> (0.5f, 6.0f), 3.0f, db()));
        g->addChild (ch (ids::clipShape, "Clip Shape", { "Smooth", "Hard", "Warm" }, 0));
        layout.add (std::move (g));
    }
    {
        auto g = std::make_unique<AudioProcessorParameterGroup> ("mb", "Multiband", " | ");
        g->addChild (on (ids::mbOn, "Multiband On", true));
        g->addChild (fl (ids::mbDepth, "Multiband Depth", NormalisableRange<float> (0.0f, 100.0f), 50.0f, percent()));
        g->addChild (fl (ids::mbThreshold, "Multiband Threshold", NormalisableRange<float> (-12.0f, 0.0f), 0.0f, signedDb()));
        g->addChild (fl (ids::mbX1, "Crossover Low", skewed (40.0f, 400.0f, 120.0f), 120.0f, hz()));
        g->addChild (fl (ids::mbX2, "Crossover Mid", skewed (300.0f, 3000.0f, 1000.0f), 1000.0f, hz()));
        g->addChild (fl (ids::mbX3, "Crossover High", skewed (2000.0f, 14000.0f, 6000.0f), 6000.0f, hz()));
        const char* amounts[] { ids::mbAmount0, ids::mbAmount1, ids::mbAmount2, ids::mbAmount3 };
        const char* names[] { "Low", "Low-Mid", "High-Mid", "High" };
        const float defaults[] { 100.0f, 100.0f, 80.0f, 60.0f };
        for (int b = 0; b < 4; ++b)
            g->addChild (fl (amounts[b], String (names[b]) + " Amount", NormalisableRange<float> (0.0f, 100.0f), defaults[b], percent()));
        g->addChild (fl (ids::mbLink, "Band Link", NormalisableRange<float> (0.0f, 100.0f), 30.0f, percent()));
        g->addChild (ch (ids::mbSolo, "Band Solo", { "Off", "Low", "Low-Mid", "High-Mid", "High" }, 0));
        layout.add (std::move (g));
    }
    {
        auto g = std::make_unique<AudioProcessorParameterGroup> ("tp", "True-Peak", " | ");
        g->addChild (on (ids::tpOn, "True-Peak On", true));
        g->addChild (fl (ids::lookahead, "Look-ahead", NormalisableRange<float> (0.5f, 5.0f), 4.0f, ms()));
        g->addChild (fl (ids::tpKnee, "Limiter Knee", NormalisableRange<float> (0.0f, 6.0f), 1.0f, db()));
        g->addChild (ch (ids::tpDetect, "Detect", { "Sample", "True-peak" }, 1));
        g->addChild (ch (ids::tpRelMode, "Release Mode", { "Auto", "Manual" }, 0));
        g->addChild (fl (ids::tpRelease, "Release", skewed (10.0f, 1000.0f, 120.0f), 120.0f, ms()));
        g->addChild (on (ids::safetyClip, "Final Clip", false));
        layout.add (std::move (g));
    }
    {
        auto g = std::make_unique<AudioProcessorParameterGroup> ("tr", "Transient Guard", " | ");
        g->addChild (on (ids::guardOn, "Guard On", true));
        g->addChild (fl (ids::guardAmount, "Guard Amount", NormalisableRange<float> (0.0f, 100.0f), 55.0f, percent()));
        g->addChild (fl (ids::guardSens, "Guard Sensitivity", NormalisableRange<float> (0.0f, 100.0f), 50.0f, percent()));
        g->addChild (fl (ids::guardHold, "Guard Hold", skewed (2.0f, 60.0f, 15.0f), 15.0f, ms()));
        g->addChild (ch (ids::guardFocus, "Guard Detect", { "Full band", "Per band" }, 0));
        layout.add (std::move (g));
    }
    {
        auto g = std::make_unique<AudioProcessorParameterGroup> ("st", "Stereo", " | ");
        g->addChild (ch (ids::processing, "Processing", { "Stereo", "Mid/Side" }, 0));
        g->addChild (fl (ids::link, "Stereo Link", NormalisableRange<float> (0.0f, 100.0f), 100.0f, percent()));
        // Mid/Side only. 0 = Side treated like Mid; + = the Side is weighed
        // that many dB quieter (takes less of the multiband reduction, keeps width).
        g->addChild (fl (ids::sideOffset, "Side Offset", NormalisableRange<float> (-12.0f, 12.0f), 0.0f, signedDb()));
        layout.add (std::move (g));
    }
    {
        auto g = std::make_unique<AudioProcessorParameterGroup> ("del", "Delivery", " | ");
        StringArray names;
        for (int i = 0; i < numTargets; ++i)
            names.add (loudnessTarget (i).name);
        g->addChild (ch (ids::target, "Loudness Target", names, 0));
        g->addChild (fl (ids::customLufs, "Custom Target", NormalisableRange<float> (-24.0f, -6.0f, 0.5f), -11.0f,
                         withText ("LUFS", [] (float v) { return String (v, 1); })));
        g->addChild (ch (ids::dither, "Dither", { "Off", "24-bit", "16-bit" }, 0));
        g->addChild (ch (ids::noiseShape, "Noise Shaping", { "Flat", "Light", "Strong" }, 1));
        g->addChild (on (ids::match, "Match", true));
        g->addChild (on (ids::delta, "Delta", false));
        // Changing it changes the latency, which hosts handle best while stopped.
        g->addChild (ch (ids::oversampling, "Oversampling", { "1x", "2x", "4x", "8x" }, 2));
        layout.add (std::move (g));
    }
    layout.add (std::make_unique<AudioParameterBool> (pid (ids::bypass), "Bypass", false));
    return layout;
}

} // namespace apx
