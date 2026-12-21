#include "LoudnessRadar.h"
#include "Theme.h"

#include <cmath>

namespace apx::ui
{
namespace
{
    constexpr float twoPi = juce::MathConstants<float>::twoPi;
    bool isAudible (float lufs) { return std::isfinite (lufs) && lufs > -69.0f; }
    juce::String signedLu (float lu) { return (lu > 0.05f ? "+" : "") + juce::String (lu, 1); }

    // Zone edges in LU against the target; each wedge is built from the zones
    // it passes through so the rings read as bands of colour.
    constexpr std::array<float, 6> zoneEdges { LoudnessRadar::minLu, -20.0f, -10.0f, 0.0f, 6.0f, LoudnessRadar::maxLu };

    const juce::Colour face { 0xff050607 }, panel { 0xff0d1015 }, grid { 0xff1a2028 }, gridStrong { 0xff2e3640 };
    const juce::Colour levelGreen { 0xff2fe05a }, levelYellow { 0xfff7d23b }, levelRed { 0xffff3b30 };
}

juce::Colour LoudnessRadar::zoneColour (float lu)
{
    if (lu < -20.0f) return juce::Colour (0xff2f4fb8);   // quiet: deep blue
    if (lu < -10.0f) return juce::Colour (0xff22b3d6);   // low: cyan
    if (lu < 0.0f)   return levelGreen;                  // up to the target
    if (lu < 6.0f)   return levelYellow;                 // above the target
    return levelRed;                                      // well above
}

LoudnessRadar::LoudnessRadar()
    : turnButton ("1 min", [this] { showTurnMenu(); })
{
    turnButton.setTooltip ("Time for one turn of the radar");
    addAndMakeVisible (turnButton);
}

void LoudnessRadar::showTurnMenu()
{
    juce::PopupMenu menu;
    for (size_t i = 0; i < turnChoices.size(); ++i)
        menu.addItem ((int) i + 1, juce::String (turnChoices[i]) + " min a turn", true, (int) i == turnIndex);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&turnButton), [safe = juce::Component::SafePointer<LoudnessRadar> (this)] (int r)
    {
        if (safe == nullptr || r <= 0)
            return;
        safe->turnIndex = r - 1;
        safe->turnButton.setText (juce::String (safe->turnMinutes()) + " min");
        safe->repaint();
    });
}

void LoudnessRadar::setHistory (const float* values, int numValues, std::uint64_t firstIndex, int pointsPerTurn)
{
    binUsed.fill (false);
    handBin = -1;
    if (numValues <= 0 || pointsPerTurn <= 0)
        return;

    const auto perTurn = static_cast<std::uint64_t> (pointsPerTurn);
    const auto newest = firstIndex + static_cast<std::uint64_t> (numValues - 1);
    for (int i = juce::jmax (0, numValues - pointsPerTurn); i < numValues; ++i)
    {
        const auto index = firstIndex + static_cast<std::uint64_t> (i);
        const auto b = static_cast<size_t> ((index % perTurn) * static_cast<std::uint64_t> (numBins) / perTurn);
        const float lu = isAudible (values[i]) ? values[i] - readings.target : minLu - 1.0f;
        // Oldest first: the first point of a bin in this turn starts it afresh, later ones keep the peak.
        binLu[b] = binUsed[b] ? juce::jmax (binLu[b], lu) : lu;
        binUsed[b] = true;
        binAge[b] = static_cast<float> (newest - index) / static_cast<float> (pointsPerTurn);
    }
    handFraction = static_cast<float> (newest % perTurn) / static_cast<float> (perTurn);
    handBin = static_cast<int> ((newest % perTurn) * static_cast<std::uint64_t> (numBins) / perTurn);
}

juce::Rectangle<float> LoudnessRadar::dialBounds() const
{
    auto area = getLocalBounds().toFloat().withTrimmedBottom (readoutArea.getHeight() + 4.0f);
    const float size = juce::jmin (area.getWidth(), area.getHeight());
    return juce::Rectangle<float> (size, size).withCentre (area.getCentre());
}

void LoudnessRadar::resized()
{
    readoutArea = getLocalBounds().toFloat().removeFromBottom (30.0f);
    const auto dial = dialBounds();
    turnButton.setBounds (juce::Rectangle<float> (52.0f, 18.0f).withPosition (getLocalBounds().toFloat().getX(), dial.getBottom() - 18.0f).toNearestInt());
}

void LoudnessRadar::paint (juce::Graphics& g)
{
    paintDial (g, dialBounds());

    // Readouts under the dial: short-term against the target, integrated LUFS.
    auto area = readoutArea;
    const auto half = area.getWidth() * 0.5f;
    auto item = [&] (juce::Rectangle<float> r, const char* caption, const juce::String& value, juce::Colour c)
    {
        g.setColour (colours::inkDim);
        g.setFont (fonts::legend (9.0f));
        g.drawText (caption, r.removeFromTop (11.0f), juce::Justification::centred, false);
        g.setColour (c);
        g.setFont (fonts::mono (13.0f));
        g.drawText (value, r, juce::Justification::centred, false);
    };
    const auto st = readings.shortTerm - readings.target;
    item (area.removeFromLeft (half), readings.hasTarget ? "SHORT-TERM LU" : "SHORT-TERM LUFS",
          ! isAudible (readings.shortTerm) ? juce::String ("--") : readings.hasTarget ? signedLu (st) : juce::String (readings.shortTerm, 1),
          isAudible (readings.shortTerm) ? zoneColour (readings.hasTarget ? st : -5.0f) : colours::inkDim);
    item (area, "INTEGRATED LUFS", isAudible (readings.integrated) ? juce::String (readings.integrated, 1) : juce::String ("--"), colours::ink);
}

void LoudnessRadar::paintDial (juce::Graphics& g, juce::Rectangle<float> dial)
{
    const auto c = dial.getCentre();
    const float rOuter = dial.getWidth() * 0.5f;
    const float ringWidth = juce::jlimit (4.0f, 9.0f, rOuter * 0.05f);
    const float labelSpace = rOuter > 120.0f ? 18.0f : 0.0f;
    const float rRing = rOuter - labelSpace - ringWidth * 0.5f;
    const float rMax = rRing - ringWidth - 4.0f;
    const float rMin = rMax * 0.22f;
    if (rMax <= 10.0f)
        return;

    auto radiusOf = [&] (float lu) { return rMin + (rMax - rMin) * juce::jlimit (0.0f, 1.0f, (lu - minLu) / (maxLu - minLu)); };
    auto circle = [&] (float r) { return juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (c); };
    auto pointAt = [&] (float r, float a) { return juce::Point<float> (c.x + r * std::sin (a), c.y - r * std::cos (a)); };

    g.setColour (face);
    g.fillEllipse (circle (rMax + 2.0f));

    // Sweep
    const float wedge = twoPi / static_cast<float> (numBins);
    for (int i = 0; i < numBins; ++i)
    {
        const auto b = static_cast<size_t> (i);
        if (! binUsed[b] || binLu[b] <= minLu)
            continue;
        const float a0 = wedge * static_cast<float> (i);
        const float alpha = 0.9f - 0.55f * juce::jlimit (0.0f, 1.0f, binAge[b]);
        for (size_t z = 0; z + 1 < zoneEdges.size(); ++z)
        {
            const float lo = zoneEdges[z], hi = juce::jmin (zoneEdges[z + 1], binLu[b]);
            if (hi <= lo)
                break;
            const float r0 = radiusOf (lo), r1 = radiusOf (hi);
            juce::Path p;
            p.addPieSegment (circle (r1), a0, a0 + wedge * 1.08f, r0 / r1);
            g.setColour (zoneColour (0.5f * (lo + zoneEdges[z + 1])).withAlpha (alpha));
            g.fillPath (p);
        }
    }

    // Grid: rings every 10 LU, spokes every 30 degrees.
    g.setColour (gridStrong.withAlpha (0.8f));
    for (float lu : { -30.0f, -20.0f, -10.0f, 10.0f })
        g.drawEllipse (circle (radiusOf (lu)), 0.8f);
    for (int k = 0; k < 12; ++k)
    {
        const float a = twoPi * static_cast<float> (k) / 12.0f;
        g.drawLine ({ pointAt (rMin, a), pointAt (rMax, a) }, 0.6f);
    }

    // Target ring
    g.setColour (accent.withAlpha (readings.hasTarget ? 0.9f : 0.35f));
    g.drawEllipse (circle (radiusOf (0.0f)), 1.6f);

    // Ring labels along the 12 o'clock spoke
    if (rMax > 60.0f)
    {
        g.setFont (fonts::mono (8.5f));
        for (float lu : { -20.0f, -10.0f, 0.0f, 10.0f })
        {
            g.setColour (lu == 0.0f ? accent : colours::inkDim);
            const auto p = pointAt (radiusOf (lu), 0.0f);
            g.drawText (lu > 0.0f ? "+" + juce::String (juce::roundToInt (lu)) : juce::String (juce::roundToInt (lu)),
                        juce::Rectangle<float> (26.0f, 11.0f).withPosition (p.x + 3.0f, p.y - 1.0f), juce::Justification::left);
        }
    }

    // Hand
    if (handBin >= 0)
    {
        const float a = twoPi * handFraction;
        g.setColour (accent.withAlpha (0.25f));
        g.drawLine ({ pointAt (rMin, a), pointAt (rMax, a) }, 4.0f);
        g.setColour (accent);
        g.drawLine ({ pointAt (rMin, a), pointAt (rMax, a) }, 1.4f);
    }

    // Centre: integrated loudness against the target.
    g.setColour (panel);
    g.fillEllipse (circle (rMin));
    g.setColour (accent.withAlpha (0.6f));
    g.drawEllipse (circle (rMin), 1.0f);
    {
        const bool hasI = isAudible (readings.integrated);
        const float iLu = readings.integrated - readings.target;
        const auto colour = ! hasI ? colours::inkDim
                          : ! readings.hasTarget ? colours::ink
                          : std::abs (iLu) <= 1.0f ? levelGreen
                          : std::abs (iLu) <= 2.0f ? levelYellow
                                                   : levelRed;
        const auto box = circle (rMin).reduced (rMin * 0.12f);
        g.setColour (colour);
        g.setFont (fonts::mono (juce::jlimit (9.0f, 30.0f, rMin * 0.5f)));
        g.drawText (! hasI ? juce::String ("--") : readings.hasTarget ? signedLu (iLu) : juce::String (readings.integrated, 1),
                    box, juce::Justification::centred, false);
    }

    // Outer ring: momentary loudness, 0 LU at the top, 5 degrees per LU.
    const float m = isAudible (readings.momentary) ? readings.momentary - readings.target : minLu - 1.0f;
    auto angleOf = [] (float lu) { return juce::jlimit (minLu, maxLu, lu) * 5.0f * juce::MathConstants<float>::pi / 180.0f; };
    for (int k = static_cast<int> (minLu); k < static_cast<int> (maxLu); ++k)
    {
        const float a0 = angleOf (static_cast<float> (k)) + 0.012f, a1 = angleOf (static_cast<float> (k + 1)) - 0.012f;
        juce::Path seg;
        seg.addCentredArc (c.x, c.y, rRing, rRing, 0.0f, a0, a1, true);
        g.setColour (static_cast<float> (k) < m ? zoneColour (static_cast<float> (k) + 0.5f) : grid);
        g.strokePath (seg, juce::PathStrokeType (ringWidth));
    }
}

} // namespace apx::ui
