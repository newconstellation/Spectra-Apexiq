#pragma once

#include "PluginProcessor.h"
#include "ui/Controls.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace apx
{

/** Test-prototype panel: every parameter on screen in the SPECTRA knob and
    switch style, grouped as the mockup's chain and drawer, with the stage
    gain-reduction meters and the loudness readout. The designed panel from
    the mockup comes after the listening tests. */
class ApexiqEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    static constexpr int width = 1180, height = 760;

    explicit ApexiqEditor (ApexiqProcessor&);
    ~ApexiqEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override {}

    /** For tests: every knob and switch on the panel, with the parameter it edits. */
    struct Placed { juce::Component* component; juce::String paramId; };
    const std::vector<Placed>& controls() const noexcept { return placed; }
    void timerCallbackForTests() { timerCallback(); }

private:
    void timerCallback() override;

    struct Group { juce::String title; juce::Rectangle<int> area; bool copper = false; };

    ui::Knob& addKnob (const char* id, const juce::String& label, int size, juce::Point<int> topLeft, ui::Knob::Ring ring);
    ui::Switch& addSwitch (const char* id, juce::StringArray labels, int buttonWidth, juce::Point<int> topLeft,
                           bool toggle = false, ui::Switch::Style style = ui::Switch::Style::normal);
    void paintMeters (juce::Graphics&);

    ApexiqProcessor& processor;
    std::vector<std::unique_ptr<juce::Component>> owned;
    std::vector<Placed> placed;
    std::vector<Group> groups;
    std::unique_ptr<ui::HeaderButton> resetButton;

    // Meter state (decaying displays)
    std::array<float, 2> inDb { -90.0f, -90.0f }, outDb { -90.0f, -90.0f };
    float clipDb = 0.0f, mbDb = 0.0f, tpDb = 0.0f, guard = 0.0f;
    std::array<float, 4> bandDb {};
    float momentary = -120.0f, shortTerm = -120.0f, integrated = -120.0f, range = 0.0f, truePeakMax = -120.0f, matchDb = 0.0f;
    int overs = 0;
    juce::Rectangle<int> meterArea { 14, 56, width - 28, 168 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ApexiqEditor)
};

} // namespace apx
