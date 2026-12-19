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
    const int top = 236;

    // Header
    addSwitch (ids::oversampling, { "1x", "2x", "4x", "8x" }, 34, { 690, 13 });
    addSwitch (ids::match, { "Match" }, 64, { 840, 13 }, true);
    addSwitch (ids::delta, { juce::String (juce::CharPointer_UTF8 ("\xce\x94 Delta")) }, 70, { 914, 13 }, true, Switch::Style::solo);
    addSwitch (ids::bypass, { "Bypass" }, 70, { 994, 13 }, true, Switch::Style::bypass);

    // Front: Input, Character, Ceiling
    groups.push_back ({ "Front", { 14, top, 330, 210 } });
    addKnob (ids::inputGain, "Input", 84, { 22, top + 30 }, R::bipolar);
    addKnob (ids::character, "Character", 84, { 128, top + 30 }, R::unipolar);
    addKnob (ids::ceiling, "Ceiling", 84, { 234, top + 30 }, R::unipolar);

    // Colour
    groups.push_back ({ "Colour", { 352, top, 260, 210 }, true });
    addSwitch (ids::colourOn, { "On" }, 40, { 560, top + 6 }, true, Switch::Style::copper);
    addSwitch (ids::colourTone, { "Clean", "Tape", "Tube", "Iron", "Clip" }, 48, { 362, top + 34 }, false, Switch::Style::copper);
    addKnob (ids::colourDrive, "Drive", 50, { 362, top + 70 }, R::copper);
    addKnob (ids::colourAsym, "Asym", 50, { 442, top + 70 }, R::copperBi);
    addSwitch (ids::colourAutoGain, { "Auto-gain" }, 80, { 522, top + 100 }, true, Switch::Style::copper);

    // Clipper
    groups.push_back ({ "Clipper", { 620, top, 250, 210 } });
    addSwitch (ids::clipOn, { "On" }, 40, { 818, top + 6 }, true);
    addKnob (ids::clipDrive, "Drive", 56, { 630, top + 34 }, R::unipolar);
    addKnob (ids::clipKnee, "Knee", 56, { 716, top + 34 }, R::unipolar);
    addSwitch (ids::clipShape, { "Smooth", "Hard", "Warm" }, 62, { 630, top + 150 });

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
    addKnob (ids::sideDepth, "Side depth", 40, { 1094, row2 + 22 }, R::unipolar);

    groups.push_back ({ "Delivery", { 890, row2 + 128, 276, 152 } });
    addSwitch (ids::target, { "Strm", "Apple", "Bcast", "Club", "Cust", "Off" }, 44, { 900, row2 + 158 });
    addKnob (ids::customLufs, "Custom", 40, { 900, row2 + 188 }, R::unipolar);
    addSwitch (ids::dither, { "Off", "24", "16" }, 40, { 980, row2 + 200 });
    addSwitch (ids::noiseShape, { "Flat", "Light", "Strong" }, 52, { 980, row2 + 236 });

    resetButton = std::make_unique<HeaderButton> ("Reset", [this] { processor.resetLoudness(); });
    resetButton->setTooltip ("Reset the integrated loudness, range, true-peak max and overs");
    addAndMakeVisible (*resetButton);
    resetButton->setBounds (meterArea.getRight() - 300, meterArea.getY() + 136, 56, 22);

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

void ApexiqEditor::timerCallback()
{
    const auto m = processor.takeMeters();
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
    const int row2 = 236 + 218;
    drawSpaced (g, "TARGET", { 1000.0f, (float) row2 + 136.0f, 150.0f, 14.0f }, juce::Justification::centredLeft, 0.14f);
    drawSpaced (g, "DITHER", { 1100.0f, (float) row2 + 204.0f, 60.0f, 14.0f }, juce::Justification::centredLeft, 0.14f);
    drawSpaced (g, "BAND SOLO", { 24.0f, (float) row2 + 244.0f, 90.0f, 14.0f }, juce::Justification::centredLeft, 0.14f);

    paintMeters (g);
}

void ApexiqEditor::paintMeters (juce::Graphics& g)
{
    const auto area = meterArea.toFloat();
    g.setColour (colours::screen);
    g.fillRoundedRectangle (area, 6.0f);

    // Level bars: In and Out, -30..0 dBFS
    auto bar = [&g] (juce::Rectangle<float> r, float db, juce::Colour c, float lo, float hi, bool fromTop)
    {
        g.setColour (juce::Colour (0xff0f1114));
        g.fillRect (r);
        const auto t = juce::jlimit (0.0f, 1.0f, (db - lo) / (hi - lo));
        g.setColour (c);
        if (fromTop)
            g.fillRect (r.withHeight (r.getHeight() * t));
        else
            g.fillRect (r.withTrimmedTop (r.getHeight() * (1.0f - t)));
    };
    const auto meterH = area.getHeight() - 40.0f;
    const auto y0 = area.getY() + 20.0f;
    g.setFont (fonts::legend (10.0f));
    auto caption = [&g] (const juce::String& s, float x, float y, float w, juce::Colour c = colours::inkDim)
    {
        g.setColour (c);
        drawSpaced (g, s, { x, y, w, 14.0f }, juce::Justification::centred, 0.1f);
    };

    float x = area.getX() + 14.0f;
    for (size_t c = 0; c < 2; ++c)
        bar ({ x + (float) c * 12.0f, y0, 10.0f, meterH }, inDb[c], juce::Colour (0xff7fd08f), -30.0f, 0.0f, false);
    caption ("IN", x - 4.0f, y0 + meterH + 3.0f, 30.0f);
    x += 46.0f;

    // Stage GR, 0..12 dB down from the top
    const std::array<std::pair<const char*, juce::Colour>, 3> stages { { { "CLIP", colours::amber }, { "MB", colours::stage1 }, { "TP", colours::mid } } };
    const std::array<float, 3> grs { clipDb, mbDb, tpDb };
    for (size_t i = 0; i < 3; ++i)
    {
        bar ({ x, y0, 22.0f, meterH }, grs[i], stages[i].second, 0.0f, 12.0f, true);
        caption (stages[i].first, x - 8.0f, y0 - 16.0f, 38.0f);
        g.setFont (fonts::mono (10.0f));
        caption (juce::String (-grs[i], 1), x - 10.0f, y0 + meterH + 3.0f, 42.0f, colours::ink);
        g.setFont (fonts::legend (10.0f));
        x += 34.0f;
    }
    x += 10.0f;
    const char* bandCaps[] { "LO", "LM", "HM", "HI" };
    for (size_t b = 0; b < 4; ++b)
    {
        bar ({ x, y0, 14.0f, meterH }, bandDb[b], colours::stage1.withAlpha (0.8f), 0.0f, 12.0f, true);
        caption (bandCaps[b], x - 8.0f, y0 - 16.0f, 30.0f);
        x += 22.0f;
    }
    x += 10.0f;
    bar ({ x, y0, 14.0f, meterH }, guard * 100.0f, colours::lift, 0.0f, 100.0f, false);
    caption ("GUARD", x - 14.0f, y0 - 16.0f, 42.0f);
    x += 40.0f;

    // Loudness readout
    const auto lx = x + 10.0f;
    g.setColour (colours::inkDim);
    g.setFont (fonts::legend (10.0f));
    drawSpaced (g, "LOUDNESS", { lx, area.getY() + 8.0f, 120.0f, 14.0f }, juce::Justification::centredLeft, 0.16f);
    g.setColour (juce::Colour (0xffe9eef4));
    g.setFont (fonts::mono (34.0f));
    g.drawText (lufsText (shortTerm), juce::Rectangle<float> (lx, area.getY() + 24.0f, 150.0f, 40.0f), juce::Justification::centredLeft);
    g.setColour (colours::inkDim);
    g.setFont (fonts::legend (10.0f));
    drawSpaced (g, "LUFS SHORT-TERM", { lx, area.getY() + 64.0f, 150.0f, 14.0f }, juce::Justification::centredLeft, 0.1f);

    const auto ceilingDb = (float) processor.apvts.getRawParameterValue (ids::ceiling)->load();
    const std::array<std::pair<juce::String, juce::String>, 6> rows { {
        { "MOMENTARY", lufsText (momentary) }, { "INTEGRATED", lufsText (integrated) }, { "RANGE", juce::String (range, 1) + " LU" },
        { "TRUE PEAK", truePeakMax < -100.0f ? juce::String ("-") : formatDb (truePeakMax) }, { "PLR", integrated < -69.0f ? juce::String ("-") : juce::String (truePeakMax - integrated, 1) },
        { "OVERS", juce::String (overs) } } };
    for (size_t i = 0; i < rows.size(); ++i)
    {
        const auto cx = lx + 170.0f + (float) (i / 3) * 150.0f, cy = area.getY() + 24.0f + (float) (i % 3) * 18.0f;
        g.setColour (colours::inkDim);
        g.setFont (fonts::legend (10.0f));
        drawSpaced (g, rows[i].first, { cx, cy, 80.0f, 14.0f }, juce::Justification::centredLeft, 0.1f);
        const bool warn = (i == 3 && truePeakMax > ceilingDb + 0.05f) || (i == 5 && overs > 0);
        g.setColour (warn ? colours::cut : colours::ink);
        g.setFont (fonts::mono (11.5f));
        g.drawText (rows[i].second, juce::Rectangle<float> (cx + 70.0f, cy, 60.0f, 14.0f), juce::Justification::centredRight);
    }

    // Target line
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
    g.setFont (fonts::legend (12.5f));
    g.drawText (note, juce::Rectangle<float> (lx, area.getY() + 96.0f, area.getRight() - lx - 70.0f, 18.0f), juce::Justification::centredLeft);
    g.setColour (colours::inkDim);
    g.setFont (fonts::legend (11.0f));
    const bool matching = processor.apvts.getRawParameterValue (ids::match)->load() > 0.5f;
    g.drawText (matching ? "Match on: Bypass plays " + formatDb (matchDb) + " dB (the processed loudness)" : "Match off: Bypass plays the raw input",
                juce::Rectangle<float> (lx, area.getY() + 116.0f, area.getRight() - lx - 70.0f, 16.0f), juce::Justification::centredLeft);

    // Out
    const auto ox = area.getRight() - 46.0f;
    for (size_t c = 0; c < 2; ++c)
        bar ({ ox + (float) c * 12.0f, y0, 10.0f, meterH }, outDb[c], juce::Colour (0xff7fd08f), -30.0f, 0.0f, false);
    const auto cy = y0 + meterH * (1.0f - juce::jlimit (0.0f, 1.0f, (ceilingDb + 30.0f) / 30.0f));
    g.setColour (colours::mid);
    g.fillRect (ox - 3.0f, cy, 28.0f, 1.0f);
    caption ("OUT", ox - 4.0f, y0 + meterH + 3.0f, 30.0f);
}

} // namespace apx
