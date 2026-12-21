#pragma once

#include "Controls.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <cstdint>
#include <functional>

namespace apx::ui
{

/** The Prism meter's loudness radar (RadarView), ported into the APEXIQ
    loudness panel: short-term loudness swept around a dial, one turn per
    chosen time, against the delivery target.

    - Distance from the centre is short-term loudness in LU against the
      target, -36 LU at the centre hole and +18 LU at the edge. The 0 LU ring
      is the target, in the radar's rose accent.
    - The hand shows now; older wedges fade the further they lie behind it.
    - The outer ring is a live momentary loudness arc, 0 LU at the top.
    - The centre shows integrated (programme) loudness against the target.
    - The button at the bottom left picks the time for one turn. */
class LoudnessRadar final : public juce::Component
{
public:
    struct Readings
    {
        float momentary = -150.0f, shortTerm = -150.0f, integrated = -150.0f;
        float target = -14.0f;
        bool hasTarget = true;
    };

    LoudnessRadar();

    void setReadings (const Readings& r) { readings = r; }
    /** values[i] is short-term LUFS for run index firstIndex + i (10 a second). */
    void setHistory (const float* values, int numValues, std::uint64_t firstIndex, int pointsPerTurn);

    /** Minutes per turn: one of turnChoices. */
    int turnMinutes() const noexcept { return turnChoices[(size_t) turnIndex]; }
    static constexpr std::array<int, 6> turnChoices { 1, 2, 4, 10, 30, 60 };

    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr float minLu = -36.0f, maxLu = 18.0f;
    static juce::Colour zoneColour (float lu);
    static inline const juce::Colour accent { 0xffff5c9d };   // the Prism radar's rose

private:
    static constexpr int numBins = 360;   // one wedge per degree

    juce::Rectangle<float> dialBounds() const;
    void paintDial (juce::Graphics&, juce::Rectangle<float> dial);
    void showTurnMenu();

    Readings readings;
    std::array<float, numBins> binLu {}, binAge {};
    std::array<bool, numBins> binUsed {};
    int handBin = -1, turnIndex = 0;
    float handFraction = 0.0f;
    HeaderButton turnButton;
    juce::Rectangle<float> readoutArea;
};

} // namespace apx::ui
