#include "PluginEditor.h"
#include "ui/Theme.h"

#include <cmath>

namespace apx
{

using namespace ui;

namespace
{
    juce::String valueText (juce::RangedAudioParameter& p, float v)
    {
        auto text = p.getText (p.convertTo0to1 (v), 0);
        const auto label = p.getLabel();
        return label.isEmpty() ? text : text + " " + label;
    }

    float decay (float shown, float target, float fall) { return target > shown ? target : shown - fall * (shown - target); }

    juce::String lufsText (float v) { return v < -69.0f ? juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x93")) : formatDb (v); }
}

ApexiqEditor::ApexiqEditor (ApexiqProcessor& p)
    : AudioProcessorEditor (p), processor (p)
{
    using R = Knob::Ring;
    const int top = 56 + meterHeight + 12;
    history.resize ((size_t) historyLength);
    radar.assign (600, -120.0f);

    // Header
    addSwitch (ids::oversampling, { "1x", "2x", "4x", "8x" }, 34, { 690, 13 });
    addSwitch (ids::match, { "Match" }, 64, { 840, 13 }, true);
    addSwitch (ids::delta, { juce::String (juce::CharPointer_UTF8 ("\xce\x94 Delta")) }, 70, { 914, 13 }, true, Switch::Style::solo);
    addSwitch (ids::bypass, { "Bypass" }, 70, { 994, 13 }, true, Switch::Style::bypass);

    // Drive (was Front): Input trim, Gain, Character, Ceiling
    groups.push_back ({ "Drive", { 14, top, 400, 210 } });
    addKnob (ids::inputGain, "Input trim", 50, { 22, top + 50 }, R::bipolar);
    addKnob (ids::gain, "Gain", 84, { 104, top + 30 }, R::unipolar);
    addKnob (ids::character, "Character", 56, { 222, top + 47 }, R::unipolar);
    addKnob (ids::ceiling, "Ceiling", 56, { 312, top + 47 }, R::unipolar);

    // Colour
    groups.push_back ({ "Colour", { 422, top, 230, 210 }, true });
    addSwitch (ids::colourOn, { "On" }, 40, { 600, top + 6 }, true, Switch::Style::copper);
    addSwitch (ids::colourTone, { "Clean", "Tape", "Tube", "Iron", "Clip" }, 44, { 432, top + 34 }, false, Switch::Style::copper);
    addKnob (ids::colourDrive, "Drive", 50, { 432, top + 66 }, R::copper);
    addKnob (ids::colourAsym, "Asym", 50, { 522, top + 66 }, R::copperBi);
    addSwitch (ids::colourAutoGain, { "Auto-gain" }, 80, { 432, top + 178 }, true, Switch::Style::copper);

    // Clipper
    groups.push_back ({ "Clipper", { 660, top, 210, 210 } });
    addSwitch (ids::clipOn, { "On" }, 40, { 818, top + 6 }, true);
    addKnob (ids::clipDrive, "Drive", 56, { 670, top + 34 }, R::unipolar);
    addKnob (ids::clipKnee, "Knee", 56, { 760, top + 34 }, R::unipolar);
    addSwitch (ids::clipShape, { "Smooth", "Hard", "Warm" }, 62, { 670, top + 150 });

    // Transient guard
    groups.push_back ({ "Transient guard", { 878, top, 288, 210 } });
    addSwitch (ids::guardOn, { "On" }, 40, { 1114, top + 6 }, true);
    addKnob (ids::guardAmount, "Amount", 56, { 888, top + 34 }, R::unipolar);
    addKnob (ids::guardSens, "Sensitivity", 50, { 974, top + 37 }, R::unipolar);
    addKnob (ids::guardHold, "Hold", 50, { 1060, top + 37 }, R::unipolar);
    addSwitch (ids::guardFocus, { "Full band", "Per band" }, 80, { 888, top + 150 });

    // Multiband
    const int row2 = top + 218;
    groups.push_back ({ "Multiband", { 14, row2, 560, 280 } });
    addSwitch (ids::mbOn, { "On" }, 40, { 522, row2 + 6 }, true);
    addKnob (ids::mbDepth, "Depth", 60, { 24, row2 + 34 }, R::unipolar);
    addKnob (ids::mbThreshold, "Threshold", 44, { 24, row2 + 140 }, R::unipolar);
    addKnob (ids::mbX1, "Low x", 44, { 120, row2 + 40 }, R::unipolar);
    addKnob (ids::mbX2, "Mid x", 44, { 200, row2 + 40 }, R::unipolar);
    addKnob (ids::mbX3, "High x", 44, { 280, row2 + 40 }, R::unipolar);
    addKnob (ids::mbLink, "Band link", 44, { 360, row2 + 40 }, R::unipolar);
    const char* amounts[] { ids::mbAmount0, ids::mbAmount1, ids::mbAmount2, ids::mbAmount3 };
    const char* bandNames[] { "Low", "Low-Mid", "High-Mid", "High" };
    for (int b = 0; b < 4; ++b)
        addKnob (amounts[b], bandNames[b], 44, { 120 + 80 * b, row2 + 140 }, R::unipolar);
    addSwitch (ids::mbSolo, { "Off", "Low", "LM", "HM", "High" }, 44, { 120, row2 + 240 }, false, Switch::Style::solo);

    // True-peak
    groups.push_back ({ "True-peak", { 582, row2, 300, 280 } });
    addSwitch (ids::tpOn, { "On" }, 40, { 830, row2 + 6 }, true);
    addKnob (ids::lookahead, "Look-ahead", 56, { 592, row2 + 34 }, R::unipolar);
    addKnob (ids::tpKnee, "Knee", 50, { 686, row2 + 37 }, R::unipolar);
    addKnob (ids::tpRelease, "Release", 50, { 780, row2 + 37 }, R::unipolar);
    addSwitch (ids::tpRelMode, { "Auto", "Manual" }, 64, { 592, row2 + 150 });
    addSwitch (ids::tpDetect, { "Sample", "True-peak" }, 76, { 730, row2 + 150 });
    addSwitch (ids::safetyClip, { "Final clip" }, 90, { 592, row2 + 190 }, true);

    // Stereo + Delivery
    groups.push_back ({ "Stereo", { 890, row2, 276, 120 } });
    addSwitch (ids::processing, { "Stereo", "Mid/Side" }, 70, { 900, row2 + 30 });
    addKnob (ids::link, "Link", 40, { 1036, row2 + 22 }, R::unipolar);
    addKnob (ids::sideOffset, "Side offset", 40, { 1094, row2 + 22 }, R::bipolar).setTooltip ("Mid/Side only. 0 dB: the Side is limited like the Mid. Positive: the Side counts as that many dB quieter, so it takes less of the multiband reduction and the width holds.");

    groups.push_back ({ "Delivery", { 890, row2 + 128, 276, 152 } });
    addSwitch (ids::target, { "Strm", "Apple", "Bcast", "Club", "Cust", "Off" }, 44, { 900, row2 + 158 });
    addKnob (ids::customLufs, "Custom", 40, { 900, row2 + 188 }, R::unipolar);
    addSwitch (ids::dither, { "Off", "24", "16" }, 40, { 980, row2 + 200 });
    addSwitch (ids::noiseShape, { "Flat", "Light", "Strong" }, 52, { 980, row2 + 236 });

    resetButton = std::make_unique<HeaderButton> ("Reset", [this] { processor.resetLoudness(); });
    resetButton->setTooltip ("Reset the integrated loudness, range, true-peak max and overs");
    addAndMakeVisible (*resetButton);
    resetButton->setBounds (meterArea.getX() + 858, meterArea.getBottom() - 30, 56, 22);
    viewButton = std::make_unique<HeaderButton> ("Radar", [this]
    {
        radarMode = ! radarMode;
        viewButton->setText (radarMode ? "Numbers" : "Radar");
        repaint (meterArea);
    });
    viewButton->setTooltip ("Switch the loudness panel between numbers and the radar (short-term loudness, one turn a minute)");
    addAndMakeVisible (*viewButton);
    viewButton->setBounds (meterArea.getX() + 920, meterArea.getBottom() - 30, 76, 22);

    setSize (width, height);
    startTimerHz (30);
}

ApexiqEditor::~ApexiqEditor() { stopTimer(); }

Knob& ApexiqEditor::addKnob (const char* id, const juce::String& label, int size, juce::Point<int> topLeft, Knob::Ring ring)
{
    auto* param = processor.apvts.getParameter (id);
    jassert (param != nullptr);
    Knob::Style style;
    style.label = label;
    style.ring = ring;
    style.onCopper = ring == Knob::Ring::copper || ring == Knob::Ring::copperBi;
    style.format = [param] (float v) { return valueText (*param, v); };
    const int w = juce::jmax (size + 30, 76);
    auto knob = std::make_unique<Knob> (*param, style, juce::Rectangle<float> ((float) (w - size) / 2.0f, 15.0f, (float) size, (float) size));
    knob->setBounds (topLeft.x, topLeft.y, w, size + 32);
    addAndMakeVisible (*knob);
    auto& ref = *knob;
    placed.push_back ({ knob.get(), id });
    owned.push_back (std::move (knob));
    return ref;
}

Switch& ApexiqEditor::addSwitch (const char* id, juce::StringArray labels, int buttonWidth, juce::Point<int> topLeft,
                                 bool toggle, Switch::Style style)
{
    auto* param = processor.apvts.getParameter (id);
    jassert (param != nullptr);
    std::vector<float> widths ((size_t) labels.size(), (float) buttonWidth);
    auto sw = std::make_unique<Switch> (labels, widths, style);
    if (toggle)
        sw->bindToggle (*param);
    else
        sw->bindChoice (*param);
    sw->setTooltip (param->getName (64));
    sw->setBounds (topLeft.x, topLeft.y, labels.size() * (buttonWidth - 1) + 1, 22);
    addAndMakeVisible (*sw);
    auto& ref = *sw;
    placed.push_back ({ sw.get(), id });
    owned.push_back (std::move (sw));
    return ref;
}

void ApexiqEditor::updateEnabled()
{
    const auto raw = [this] (const char* id) { return processor.apvts.getRawParameterValue (id)->load(); };
    const auto on = [&] (const char* id) { return raw (id) > 0.5f; };
    const bool colour = on (ids::colourOn), shaped = colour && raw (ids::colourTone) > 0.5f;
    const bool mb = on (ids::mbOn), tp = on (ids::tpOn), guard = on (ids::guardOn), clip = on (ids::clipOn);
    const std::vector<std::pair<juce::String, bool>> rules {
        { ids::colourTone, colour }, { ids::colourAutoGain, shaped }, { ids::colourDrive, shaped }, { ids::colourAsym, shaped },
        { ids::clipDrive, clip }, { ids::clipShape, clip }, { ids::clipKnee, clip && (int) raw (ids::clipShape) != 1 },
        { ids::guardAmount, guard }, { ids::guardSens, guard }, { ids::guardHold, guard }, { ids::guardFocus, guard },
        { ids::mbDepth, mb }, { ids::mbThreshold, mb }, { ids::mbX1, mb }, { ids::mbX2, mb }, { ids::mbX3, mb }, { ids::mbLink, mb },
        { ids::mbAmount0, mb }, { ids::mbAmount1, mb }, { ids::mbAmount2, mb }, { ids::mbAmount3, mb },
        { ids::lookahead, tp }, { ids::tpKnee, tp }, { ids::tpRelMode, tp }, { ids::tpDetect, tp },
        { ids::tpRelease, tp && (int) raw (ids::tpRelMode) == 1 },
        { ids::sideOffset, (int) raw (ids::processing) == 1 },
        { ids::customLufs, (int) raw (ids::target) == 4 },
        { ids::noiseShape, (int) raw (ids::dither) != 0 },
    };
    for (const auto& [id, enabled] : rules)
        for (auto& p : placed)
            if (p.paramId == id && p.component->isEnabled() != enabled)
            {
                p.component->setEnabled (enabled);
                p.component->repaint();
            }
}

void ApexiqEditor::timerCallback()
{
    updateEnabled();
    const auto m = processor.takeMeters();
    {
        std::array<ApexiqProcessor::HistoryPoint, 256> fresh;
        const auto got = processor.readHistory (fresh.data(), (int) fresh.size());
        if (got > 0)
        {
            const auto keep = (size_t) juce::jmin (got, historyLength);
            std::move (history.begin() + (std::ptrdiff_t) keep, history.end(), history.begin());
            std::copy (fresh.begin() + (got - (int) keep), fresh.begin() + got, history.end() - (std::ptrdiff_t) keep);
        }
    }
    const auto ceilingNow = (float) processor.apvts.getRawParameterValue (ids::ceiling)->load();
    const std::array<float, 2> peaks { juce::Decibels::gainToDecibels (juce::jmax (m.in[0], m.in[1]), -120.0f),
                                       juce::Decibels::gainToDecibels (juce::jmax (m.out[0], m.out[1]), -120.0f) };
    for (size_t k = 0; k < 2; ++k)
    {
        holdDb[k] = juce::jmax (holdDb[k], peaks[k]);
        // IN: driven over full scale. OUT: over the ceiling (a true over) or full scale.
        const auto limit = k == 0 ? 0.0f : juce::jmin (0.0f, ceilingNow + 0.05f);
        if (peaks[k] > limit)
        {
            overFrames[k] = 60;   // 2 s at 30 Hz
            overLatched[k] = true;
        }
        else if (overFrames[k] > 0)
            --overFrames[k];
    }
    for (size_t c = 0; c < 2; ++c)
    {
        inDb[c] = decay (inDb[c], juce::Decibels::gainToDecibels (m.in[c], -90.0f), 0.08f);
        outDb[c] = decay (outDb[c], juce::Decibels::gainToDecibels (m.out[c], -90.0f), 0.08f);
    }
    clipDb = decay (clipDb, m.clipDb, 0.12f);
    mbDb = decay (mbDb, m.multibandDb, 0.12f);
    tpDb = decay (tpDb, m.truePeakDb, 0.12f);
    guard = decay (guard, m.guard, 0.1f);
    for (size_t b = 0; b < 4; ++b)
        bandDb[b] = decay (bandDb[b], m.bandDb[b], 0.12f);
    const auto& l = processor.loudness();
    momentary = l.momentaryLufs();
    shortTerm = l.shortTermLufs();
    integrated = (float) l.integratedLufs();
    range = (float) l.loudnessRange();
    truePeakMax = l.truePeakMaxDb();
    overs = l.overCount();
    matchDb = processor.matchGainDb();
    if (++radarTick >= 3)   // 10 points a second: 600 = one minute a turn
    {
        radarTick = 0;
        radar[(size_t) radarPos] = shortTerm;
        radarPos = (radarPos + 1) % (int) radar.size();
    }
    repaint (meterArea);
}

void ApexiqEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (colours::chassisHi, (float) width * 0.5f, 0.0f, colours::chassisLo, (float) width * 0.5f, (float) height, false));
    g.fillAll();

    // Header
    g.setColour (juce::Colour (0xffe7eaee));
    g.setFont (fonts::display (15.0f));
    drawSpaced (g, "SPECTRA", { 22.0f, 12.0f, 120.0f, 24.0f }, juce::Justification::centredLeft, 0.16f);
    g.setColour (colours::copperHi);
    drawSpaced (g, "|", { 146.0f, 12.0f, 14.0f, 24.0f }, juce::Justification::centred, 0.0f);
    g.setColour (juce::Colour (0xffe7eaee));
    drawSpaced (g, "APEXIQ", { 166.0f, 12.0f, 120.0f, 24.0f }, juce::Justification::centredLeft, 0.16f);
    g.setColour (colours::inkDim);
    g.setFont (fonts::legend (11.0f));
    drawSpaced (g, juce::String (juce::CharPointer_UTF8 ("Mastering limiter  \xc2\xb7  test prototype v")) + JucePlugin_VersionString, { 290.0f, 12.0f, 330.0f, 24.0f }, juce::Justification::centredLeft, 0.18f);
    drawSpaced (g, "OVERSAMPLE", { 596.0f, 12.0f, 88.0f, 24.0f }, juce::Justification::centredRight, 0.14f);
    g.setColour (colours::groove);
    g.fillRect (0, 46, width, 1);

    // Groups
    for (const auto& grp : groups)
    {
        const auto r = grp.area.toFloat();
        if (grp.copper)
        {
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff8a5330), r.getX(), r.getY(), juce::Colour (0xff5a321b), r.getX(), r.getBottom(), false));
            g.fillRoundedRectangle (r, 6.0f);
        }
        else
        {
            g.setColour (juce::Colour (0x40000000));
            g.fillRoundedRectangle (r, 6.0f);
            g.setColour (colours::groove);
            g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.0f);
        }
        g.setColour (grp.copper ? juce::Colour (0xfffff1e2) : colours::title);
        g.setFont (fonts::legendBold (12.0f));
        drawSpaced (g, grp.title.toUpperCase(), r.reduced (10.0f, 6.0f).withHeight (18.0f), juce::Justification::centredLeft, 0.16f);
    }

    // Captions for the switch rows that have none
    g.setColour (colours::inkDim);
    g.setFont (fonts::legend (10.0f));
    const int row2 = 56 + meterHeight + 12 + 218;
    drawSpaced (g, "TARGET", { 1000.0f, (float) row2 + 136.0f, 150.0f, 14.0f }, juce::Justification::centredLeft, 0.14f);
    drawSpaced (g, "DITHER", { 1100.0f, (float) row2 + 204.0f, 60.0f, 14.0f }, juce::Justification::centredLeft, 0.14f);
    drawSpaced (g, "BAND SOLO", { 24.0f, (float) row2 + 244.0f, 90.0f, 14.0f }, juce::Justification::centredLeft, 0.14f);

    paintMeters (g);
}

void ApexiqEditor::mouseDown (const juce::MouseEvent& e)
{
    // Click an IN/OUT peak readout (or its light) to clear the hold and the OVER light.
    const auto p = e.position;
    for (size_t k = 0; k < 2; ++k)
        if ((k == 0 ? inReadout : outReadout).expanded (4.0f, 4.0f).contains (p))
        {
            holdDb[k] = -120.0f;
            overLatched[k] = false;
            overFrames[k] = 0;
            repaint (meterArea);
        }
}

namespace
{
    /** Level bar with colour zones: green, yellow from `warnDb`, red from `overDb`. */
    void zonedBar (juce::Graphics& g, juce::Rectangle<float> r, float db, float lo, float hi, float warnDb, float overDb)
    {
        g.setColour (juce::Colour (0xff0f1114));
        g.fillRect (r);
        auto y = [&] (float d) { return r.getBottom() - r.getHeight() * juce::jlimit (0.0f, 1.0f, (d - lo) / (hi - lo)); };
        const auto top = y (db);
        const std::array<std::tuple<float, float, juce::Colour>, 3> zones { {
            { lo, warnDb, juce::Colour (0xff6fcf86) }, { warnDb, overDb, juce::Colour (0xffe8c547) }, { overDb, hi, juce::Colour (0xffe5484d) } } };
        for (const auto& [a, b, c] : zones)
        {
            // dim backing so the zones read even when silent
            g.setColour (c.withAlpha (0.10f));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (r.getX(), y (b), r.getRight(), y (a)));
            const auto zt = juce::jmax (top, y (b)), zb = y (a);
            if (zt < zb)
            {
                g.setColour (c);
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (r.getX(), zt, r.getRight(), zb));
            }
        }
    }
}

void ApexiqEditor::paintMeters (juce::Graphics& g)
{
    const auto area = meterArea.toFloat();
    g.setColour (colours::screen);
    g.fillRoundedRectangle (area, 6.0f);

    // GR bars, 0..12 dB down from the top
    auto grBar = [&g] (juce::Rectangle<float> r, float db, juce::Colour c, float hi)
    {
        g.setColour (juce::Colour (0xff0f1114));
        g.fillRect (r);
        g.setColour (c);
        g.fillRect (r.withHeight (r.getHeight() * juce::jlimit (0.0f, 1.0f, db / hi)));
    };
    const auto y0 = area.getY() + 44.0f;
    const auto meterH = area.getBottom() - 24.0f - y0;
    auto caption = [&g] (const juce::String& s, float x, float y, float w, juce::Colour c = colours::inkDim)
    {
        g.setColour (c);
        drawSpaced (g, s, { x, y, w, 14.0f }, juce::Justification::centred, 0.1f);
    };
    const auto ceilingDb = (float) processor.apvts.getRawParameterValue (ids::ceiling)->load();

    // IN / OUT: -36..+6 dBFS, zones, OVER light and peak hold above.
    constexpr float lvLo = -36.0f, lvHi = 6.0f;
    auto levelMeter = [&] (float x, size_t k, const std::array<float, 2>& db, const char* name)
    {
        const auto warn = k == 0 ? -12.0f : ceilingDb - 3.0f;
        const auto over = k == 0 ? 0.0f : juce::jmin (0.0f, ceilingDb + 0.05f);
        for (size_t c = 0; c < 2; ++c)
            zonedBar (g, { x + (float) c * 12.0f, y0, 10.0f, meterH }, db[c], lvLo, lvHi, warn, over);
        // 0 dBFS tick and (OUT) the ceiling
        auto yv = [&] (float d) { return y0 + meterH * (1.0f - juce::jlimit (0.0f, 1.0f, (d - lvLo) / (lvHi - lvLo))); };
        g.setColour (colours::ink.withAlpha (0.6f));
        g.fillRect (x - 3.0f, std::round (yv (0.0f)), 28.0f, 1.0f);
        if (k == 1)
        {
            g.setColour (colours::mid);
            g.fillRect (x - 3.0f, std::round (yv (ceilingDb)), 28.0f, 1.0f);
        }
        // OVER light
        const bool lit = overFrames[k] > 0 || overLatched[k];
        const juce::Rectangle<float> led { x - 2.0f, area.getY() + 8.0f, 26.0f, 12.0f };
        g.setColour (lit ? juce::Colour (0xffff3b3f) : juce::Colour (0xff3a1416));
        g.fillRoundedRectangle (led, 2.0f);
        g.setColour (lit ? juce::Colours::white : colours::inkDim.withAlpha (0.6f));
        g.setFont (fonts::legendBold (8.5f));
        g.drawText ("OVER", led, juce::Justification::centred, false);
        // peak hold readout
        const juce::Rectangle<float> rd { x - 8.0f, area.getY() + 22.0f, 38.0f, 14.0f };
        (k == 0 ? inReadout : outReadout) = rd.getUnion (led);
        g.setFont (fonts::mono (10.0f));
        g.setColour (holdDb[k] > over ? juce::Colour (0xffff5a5e) : colours::ink);
        g.drawText (holdDb[k] < -100.0f ? juce::String ("-") : formatDb (holdDb[k]), rd, juce::Justification::centred, false);
        caption (name, x - 4.0f, y0 + meterH + 4.0f, 30.0f);
        // dB scale: right of IN, left of OUT
        g.setFont (fonts::mono (9.0f));
        for (float d = 0.0f; d >= lvLo; d -= 6.0f)
        {
            const auto yy = yv (d);
            g.setColour (d == 0.0f ? juce::Colour (0xffe5484d).withAlpha (0.9f) : colours::ink.withAlpha (0.5f));
            const juce::Rectangle<float> lab = k == 0 ? juce::Rectangle<float> (x + 24.0f, yy - 6.0f, 20.0f, 12.0f)
                                                      : juce::Rectangle<float> (x - 24.0f, yy - 6.0f, 20.0f, 12.0f);
            g.drawText (d == 0.0f ? juce::String ("0") : juce::String (d, 0), lab,
                        k == 0 ? juce::Justification::centredLeft : juce::Justification::centredRight, false);
        }
    };

    float x = area.getX() + 14.0f;
    levelMeter (x, 0, inDb, "IN");
    x += 48.0f;

    // History
    const juce::Rectangle<float> hist { x, area.getY() + 8.0f, 540.0f, area.getHeight() - 16.0f };
    paintHistory (g, hist);
    x = hist.getRight() + 18.0f;

    // Stage GR, with a dB scale (0 at the top, 12 dB down at the bottom)
    constexpr float grMax = 12.0f;
    auto yGr = [&] (float d) { return y0 + meterH * d / grMax; };
    g.setFont (fonts::mono (9.5f));
    for (float d = 0.0f; d <= grMax; d += 3.0f)
    {
        g.setColour (colours::ink.withAlpha (0.55f));
        g.drawText (d == 0.0f ? juce::String ("0") : "-" + juce::String (d, 0),
                    juce::Rectangle<float> (x - 6.0f, yGr (d) - 6.0f, 20.0f, 12.0f), juce::Justification::centredRight, false);
    }
    x += 20.0f;
    const auto grLeft = x;
    g.setFont (fonts::legend (10.0f));
    const std::array<std::pair<const char*, juce::Colour>, 3> stages { { { "CLIP", colours::amber }, { "MB", colours::stage1 }, { "TP", colours::mid } } };
    const std::array<float, 3> grs { clipDb, mbDb, tpDb };
    for (size_t i = 0; i < 3; ++i)
    {
        grBar ({ x, y0, 22.0f, meterH }, grs[i], stages[i].second, 12.0f);
        caption (stages[i].first, x - 8.0f, y0 - 16.0f, 38.0f);
        g.setFont (fonts::mono (10.0f));
        caption (juce::String (-grs[i], 1), x - 10.0f, y0 + meterH + 4.0f, 42.0f, colours::ink);
        g.setFont (fonts::legend (10.0f));
        x += 32.0f;
    }
    x += 6.0f;
    const char* bandCaps[] { "LO", "LM", "HM", "HI" };
    for (size_t b = 0; b < 4; ++b)
    {
        grBar ({ x, y0, 14.0f, meterH }, bandDb[b], colours::stage1.withAlpha (0.8f), 12.0f);
        caption (bandCaps[b], x - 8.0f, y0 - 16.0f, 30.0f);
        x += 20.0f;
    }
    // tick lines across the GR bars, over the fills so they read at any level
    for (float d = 3.0f; d < grMax; d += 3.0f)
    {
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.fillRect (grLeft - 2.0f, std::round (yGr (d)), x - 6.0f - grLeft + 4.0f, 1.0f);
        g.setColour (colours::ink.withAlpha (0.18f));
        g.fillRect (grLeft - 4.0f, std::round (yGr (d)), 3.0f, 1.0f);
    }
    x += 6.0f;
    {
        const juce::Rectangle<float> r { x, y0, 14.0f, meterH };
        g.setColour (juce::Colour (0xff0f1114));
        g.fillRect (r);
        g.setColour (colours::lift);
        g.fillRect (r.withTrimmedTop (r.getHeight() * (1.0f - juce::jlimit (0.0f, 1.0f, guard))));
        caption ("GUARD", x - 14.0f, y0 - 16.0f, 42.0f);
    }
    x += 30.0f;

    // Loudness column
    const auto lx = x;
    const auto ox = area.getRight() - 46.0f;
    const auto lw = ox - 28.0f - lx;
    g.setColour (colours::inkDim);
    g.setFont (fonts::legend (10.0f));
    drawSpaced (g, radarMode ? "LOUDNESS RADAR  (1 MIN)" : "LOUDNESS", { lx, area.getY() + 8.0f, lw, 14.0f }, juce::Justification::centredLeft, 0.16f);
    if (radarMode)
    {
        const auto ti = juce::roundToInt (processor.apvts.getRawParameterValue (ids::target)->load());
        auto tl = loudnessTarget (ti).lufs;
        if (std::isnan (tl))
            tl = processor.apvts.getRawParameterValue (ids::customLufs)->load();
        paintRadar (g, { lx, area.getY() + 24.0f, lw, area.getHeight() - 64.0f }, std::isinf (tl) ? -14.0f : (float) tl, ! std::isinf (tl));
    }
    else
    {
    g.setColour (juce::Colour (0xffe9eef4));
    g.setFont (fonts::mono (32.0f));
    g.drawText (lufsText (shortTerm), juce::Rectangle<float> (lx, area.getY() + 22.0f, lw, 38.0f), juce::Justification::centredLeft);
    g.setColour (colours::inkDim);
    g.setFont (fonts::legend (10.0f));
    drawSpaced (g, "LUFS SHORT-TERM", { lx, area.getY() + 60.0f, lw, 14.0f }, juce::Justification::centredLeft, 0.1f);

    const std::array<std::pair<juce::String, juce::String>, 6> rows { {
        { "MOMENTARY", lufsText (momentary) }, { "INTEGRATED", lufsText (integrated) }, { "RANGE", juce::String (range, 1) + " LU" },
        { "TRUE PEAK", truePeakMax < -100.0f ? juce::String ("-") : formatDb (truePeakMax) }, { "PLR", integrated < -69.0f ? juce::String ("-") : juce::String (truePeakMax - integrated, 1) },
        { "OVERS", juce::String (overs) } } };
    for (size_t i = 0; i < rows.size(); ++i)
    {
        const auto cy = area.getY() + 80.0f + (float) i * 15.0f;
        g.setColour (colours::inkDim);
        g.setFont (fonts::legend (10.0f));
        drawSpaced (g, rows[i].first, { lx, cy, 90.0f, 14.0f }, juce::Justification::centredLeft, 0.1f);
        const bool warn = (i == 3 && truePeakMax > ceilingDb + 0.05f) || (i == 5 && overs > 0);
        g.setColour (warn ? colours::cut : colours::ink);
        g.setFont (fonts::mono (11.5f));
        g.drawText (rows[i].second, juce::Rectangle<float> (lx + 90.0f, cy, lw - 90.0f, 14.0f), juce::Justification::centredRight);
    }

    // Target note
    const auto targetIndex = juce::roundToInt (processor.apvts.getRawParameterValue (ids::target)->load());
    const auto& target = loudnessTarget (targetIndex);
    double targetLufs = target.lufs;
    if (std::isnan (targetLufs))
        targetLufs = processor.apvts.getRawParameterValue (ids::customLufs)->load();
    juce::String note;
    if (std::isinf (targetLufs))
        note = "No target: loudness is measured only.";
    else if (integrated < -69.0f)
        note = juce::String (target.name) + " target " + formatDb ((float) targetLufs) + " LUFS: play some audio to measure.";
    else
    {
        const auto d = integrated - (float) targetLufs;
        const juce::String who = std::isnan (target.lufs) ? "your custom target" : juce::String (target.name) + " (" + formatDb ((float) targetLufs) + ")";
        if (std::abs (d) <= 0.5f)
            note = "On target for " + who + ".";
        else if (target.lufs == -8.0)
            note = juce::String (std::abs (d), 1) + " LU " + (d > 0 ? "over" : "under") + " the club reference.";
        else if (d > 0)
            note = juce::String (d, 1) + " LU over " + who + (std::isnan (target.lufs) ? "." : ": it will be turned down " + juce::String (d, 1) + " dB.");
        else
            note = juce::String (-d, 1) + " LU under " + who + ".";
    }
    g.setColour (colours::ink);
    g.setFont (fonts::legend (11.5f));
    g.drawFittedText (note, juce::Rectangle<float> (lx, area.getY() + 174.0f, lw, 32.0f).toNearestInt(), juce::Justification::topLeft, 2, 1.0f);
    g.setColour (colours::inkDim);
    g.setFont (fonts::legend (10.5f));
    const bool matching = processor.apvts.getRawParameterValue (ids::match)->load() > 0.5f;
    g.drawFittedText (matching ? "Match on: Bypass plays " + formatDb (matchDb) + " dB" : "Match off: Bypass plays the raw input",
                      juce::Rectangle<float> (lx, area.getY() + 208.0f, lw, 30.0f).toNearestInt(), juce::Justification::topLeft, 2, 1.0f);

    }

    // Out
    levelMeter (ox, 1, outDb, "OUT");
}

void ApexiqEditor::paintRadar (juce::Graphics& g, juce::Rectangle<float> b, float targetLufs, bool hasTarget)
{
    // Short-term loudness swept clockwise from 12 o'clock, one turn a minute.
    // Radius: target on the bright ring, +6 LU at the rim, -24 LU at the centre.
    // Wedges: green under the target, yellow within 1 LU of it, red over.
    const auto R = juce::jmin (b.getWidth(), b.getHeight() - 22.0f) * 0.5f - 2.0f;
    const juce::Point<float> c { b.getX() + b.getWidth() * 0.5f, b.getY() + R + 2.0f };
    auto rad = [&] (float lufs) { return R * juce::jlimit (0.0f, 1.0f, (lufs - targetLufs + 24.0f) / 30.0f); };
    g.setColour (juce::Colour (0xff0d0f12));
    g.fillEllipse (c.x - R, c.y - R, 2.0f * R, 2.0f * R);

    const auto n = (int) radar.size();
    const auto twoPi = juce::MathConstants<float>::twoPi;
    for (int i = 0; i < n; ++i)
    {
        const auto v = radar[(size_t) i];
        if (v < -69.0f)
            continue;
        const auto age = (float) ((radarPos - 1 - i + n) % n) / (float) n;   // 0 newest .. 1 oldest
        const auto rel = v - targetLufs;
        const auto col = rel > 1.0f ? juce::Colour (0xffe5484d) : rel >= -1.0f ? juce::Colour (0xffe8c547) : juce::Colour (0xff6fcf86);
        const auto a0 = twoPi * (float) i / (float) n, a1 = twoPi * (float) (i + 1) / (float) n;
        const auto rr = rad (v);
        juce::Path w;
        w.startNewSubPath (c);
        w.lineTo (c.getPointOnCircumference (rr, a0));
        w.lineTo (c.getPointOnCircumference (rr, a1 + 0.002f));
        w.closeSubPath();
        g.setColour (col.withAlpha (0.85f - 0.6f * age));
        g.fillPath (w);
    }
    // rings and labels
    g.setFont (fonts::mono (9.0f));
    for (float rel : { -18.0f, -12.0f, -6.0f, 0.0f })
    {
        const auto rr = rad (targetLufs + rel);
        g.setColour (rel == 0.0f ? colours::mid.withAlpha (0.9f) : colours::ink.withAlpha (0.14f));
        g.drawEllipse (c.x - rr, c.y - rr, 2.0f * rr, 2.0f * rr, rel == 0.0f ? 1.4f : 1.0f);
        g.setColour (rel == 0.0f ? colours::mid : colours::ink.withAlpha (0.45f));
        g.drawText (juce::String (targetLufs + rel, 0), juce::Rectangle<float> (c.x + 2.0f, c.y - rr - 1.0f, 30.0f, 11.0f), juce::Justification::centredLeft, false);
    }
    g.setColour (colours::ink.withAlpha (0.25f));
    g.drawEllipse (c.x - R, c.y - R, 2.0f * R, 2.0f * R, 1.0f);
    // sweep
    const auto now = twoPi * (float) radarPos / (float) n;
    g.setColour (juce::Colours::white.withAlpha (0.7f));
    g.drawLine ({ c, c.getPointOnCircumference (R, now) }, 1.2f);
    // centre: integrated
    g.setColour (juce::Colour (0xd90d0f12));
    g.fillEllipse (c.x - 26.0f, c.y - 16.0f, 52.0f, 32.0f);
    g.setColour (juce::Colour (0xffe9eef4));
    g.setFont (fonts::mono (15.0f));
    g.drawText (lufsText (integrated), juce::Rectangle<float> (c.x - 30.0f, c.y - 13.0f, 60.0f, 16.0f), juce::Justification::centred, false);
    g.setColour (colours::inkDim);
    g.setFont (fonts::legend (8.5f));
    g.drawText ("INTEGRATED", juce::Rectangle<float> (c.x - 30.0f, c.y + 2.0f, 60.0f, 11.0f), juce::Justification::centred, false);
    // values under the dial
    g.setFont (fonts::mono (10.5f));
    g.setColour (colours::ink);
    const auto line = "S " + lufsText (shortTerm) + "   M " + lufsText (momentary) + "   TP " + (truePeakMax < -100.0f ? juce::String ("-") : formatDb (truePeakMax))
                      + (hasTarget ? "" : "   (no target: ring = -14)");
    g.drawFittedText (line, juce::Rectangle<float> (b.getX(), c.y + R + 4.0f, b.getWidth(), 14.0f).toNearestInt(), juce::Justification::centred, 1, 0.8f);
}

void ApexiqEditor::paintHistory (juce::Graphics& g, juce::Rectangle<float> b)
{
    // 6 s scrolling right to left. Lower part: input level (grey fill, after
    // Input gain) and output (white line), dBFS, with 0 dBFS and the ceiling.
    // Upper part: gain reduction hanging from the zero line, clipper on top,
    // multiband under it, true-peak under that; guard ticks along the top.
    g.setColour (juce::Colour (0xff0d0f12));
    g.fillRoundedRectangle (b, 4.0f);
    g.setColour (colours::inkDim);
    g.setFont (fonts::legend (10.0f));
    drawSpaced (g, "LEVEL + GAIN REDUCTION HISTORY", b.reduced (8.0f, 3.0f).withHeight (14.0f), juce::Justification::centredLeft, 0.14f);
    // legend
    {
        float lxp = b.getRight() - 8.0f;
        const std::array<std::pair<const char*, juce::Colour>, 4> keys { { { "TP", colours::mid }, { "MB", colours::stage1 }, { "CLIP", colours::amber }, { "OUT", juce::Colour (0xffeef2f6) } } };
        g.setFont (fonts::legend (9.5f));
        for (const auto& [name, c] : keys)
        {
            const auto w = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), name) + 16.0f;
            lxp -= w;
            g.setColour (c);
            g.fillRect (lxp, b.getY() + 8.0f, 8.0f, 4.0f);
            g.setColour (colours::inkDim);
            g.drawText (name, juce::Rectangle<float> (lxp + 10.0f, b.getY() + 3.0f, w - 10.0f, 14.0f), juce::Justification::centredLeft, false);
        }
    }

    const auto W = b.getWidth() - 34.0f;
    const auto top = b.getY() + 24.0f, gBot = top + (b.getHeight() - 34.0f) * 0.38f, lTop = gBot + 10.0f, bot = b.getBottom() - 8.0f;
    constexpr float grMax = 12.0f, lvLo = -36.0f, lvHi = 6.0f;
    auto yG = [&] (float gr) { return top + juce::jlimit (0.0f, grMax, gr) / grMax * (gBot - top); };
    auto yL = [&] (float db) { return lTop + (lvHi - juce::jlimit (lvLo, lvHi, db)) / (lvHi - lvLo) * (bot - lTop); };
    const auto x0 = b.getX();

    g.setFont (fonts::mono (9.5f));
    for (float gr : { 0.0f, 6.0f, 12.0f })
    {
        const auto y = std::round (yG (gr)) + 0.5f;
        g.setColour (colours::ink.withAlpha (gr == 0.0f ? 0.18f : 0.06f));
        g.fillRect (x0, y - 0.5f, W, 1.0f);
        g.setColour (colours::ink.withAlpha (0.4f));
        g.drawText (gr == 0.0f ? juce::String ("0") : "-" + juce::String (gr, 0), juce::Rectangle<float> (x0 + W + 2.0f, y - 6.0f, 30.0f, 12.0f), juce::Justification::centredLeft, false);
    }
    for (float d : { 0.0f, -12.0f, -24.0f, -36.0f })
    {
        const auto y = std::round (yL (d)) + 0.5f;
        g.setColour (d == 0.0f ? juce::Colour (0x66e5484d) : colours::ink.withAlpha (0.06f));
        g.fillRect (x0, y - 0.5f, W, 1.0f);
        g.setColour (d == 0.0f ? juce::Colour (0xffe5484d) : colours::ink.withAlpha (0.4f));
        g.drawText (d == 0.0f ? juce::String ("0") : juce::String (d, 0), juce::Rectangle<float> (x0 + W + 2.0f, y - 6.0f, 30.0f, 12.0f), juce::Justification::centredLeft, false);
    }

    const auto n = (int) history.size();
    const auto dx = W / (float) (n - 1);
    auto X = [&] (int i) { return x0 + (float) i * dx; };
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (juce::Rectangle<float> (x0, lTop - 2.0f, W, bot - lTop + 4.0f).toNearestInt());
        juce::Path fill;
        fill.startNewSubPath (X (0), bot + 4.0f);
        for (int i = 0; i < n; ++i)
            fill.lineTo (X (i), yL (history[(size_t) i].inDb));
        fill.lineTo (X (n - 1), bot + 4.0f);
        fill.closeSubPath();
        g.setColour (colours::ink.withAlpha (0.22f));
        g.fillPath (fill);
        // input over full scale, in red
        for (int i = 0; i < n; ++i)
            if (history[(size_t) i].inDb > 0.0f)
            {
                g.setColour (juce::Colour (0xb0e5484d));
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (X (i) - dx * 0.5f, yL (history[(size_t) i].inDb), X (i) + dx * 0.5f, yL (0.0f)));
            }
        // ceiling
        const auto ceilingDb = (float) processor.apvts.getRawParameterValue (ids::ceiling)->load();
        g.setColour (colours::mid.withAlpha (0.7f));
        const float dashes[] { 4.0f, 4.0f };
        g.drawDashedLine ({ x0, yL (ceilingDb), x0 + W, yL (ceilingDb) }, dashes, 2, 1.0f);
        juce::Path out;
        for (int i = 0; i < n; ++i)
            i == 0 ? out.startNewSubPath (X (i), yL (history[(size_t) i].outDb)) : out.lineTo (X (i), yL (history[(size_t) i].outDb));
        g.setColour (juce::Colour (0xffeef2f6));
        g.strokePath (out, juce::PathStrokeType (1.4f));
    }

    // Stacked GR: clip from 0, MB under it, TP under that.
    auto stacked = [&] (auto lowerOf, auto upperOf, juce::Colour c)
    {
        juce::Path area;
        for (int i = 0; i < n; ++i)
        {
            const juce::Point<float> pt { X (i), yG (upperOf (history[(size_t) i])) };
            i == 0 ? area.startNewSubPath (pt) : area.lineTo (pt);
        }
        for (int i = n - 1; i >= 0; --i)
            area.lineTo (X (i), yG (lowerOf (history[(size_t) i])));
        area.closeSubPath();
        g.setColour (c.withAlpha (0.75f));
        g.fillPath (area);
    };
    using HP = ApexiqProcessor::HistoryPoint;
    stacked ([] (const HP&) { return 0.0f; }, [] (const HP& h) { return h.clipDb; }, colours::amber);
    stacked ([] (const HP& h) { return h.clipDb; }, [] (const HP& h) { return h.clipDb + h.multibandDb; }, colours::stage1);
    stacked ([] (const HP& h) { return h.clipDb + h.multibandDb; }, [] (const HP& h) { return h.clipDb + h.multibandDb + h.truePeakDb; }, colours::mid);

    // Guard ticks just under the title
    for (int i = 0; i < n; ++i)
        if (history[(size_t) i].guard > 0.2f)
        {
            g.setColour (colours::lift.withAlpha (juce::jlimit (0.3f, 1.0f, history[(size_t) i].guard)));
            g.fillRect (X (i) - dx * 0.5f, top - 6.0f, juce::jmax (1.0f, dx), 3.0f);
        }
}

} // namespace apx
