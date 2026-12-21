#pragma once

#include "Parameters.h"
#include "dsp/BypassSwitch.h"
#include "dsp/LatencyDelay.h"
#include "dsp/LimiterEngine.h"
#include "dsp/Loudness.h"
#include "dsp/LoudnessHistory.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

namespace apx
{

/** SPECTRA | APEXIQ, test prototype.

    Input gain, one oversampler around the limiter engine's Colour, Clipper
    and Multiband stages, its True-peak limiter at the session rate, the
    final clip, then Delta or the bypass dip
    (loudness matched), dither, and the loudness meter on what leaves.
*/
class ApexiqProcessor final : public juce::AudioProcessor
{
public:
    ApexiqProcessor();

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    void reset() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorParameter* getBypassParameter() const override { return bypassParam; }

    juce::AudioProcessorValueTreeState apvts;

    /** Meters for the editor (largest since the last call; lock free). */
    struct Meters
    {
        std::array<float, 2> in {}, out {};       // linear peak, L/R
        float clipDb = 0.0f, multibandDb = 0.0f, truePeakDb = 0.0f, guard = 0.0f;
        std::array<float, 4> bandDb {};
    };
    Meters takeMeters() noexcept;

    /** The level and gain-reduction history: one point per 10 ms, written by
        the audio thread into a lock-free queue, read by the editor. */
    struct HistoryPoint
    {
        float inDb = -120.0f, outDb = -120.0f;                  // peak over the step (input after trim and Gain, output)
        float clipDb = 0.0f, multibandDb = 0.0f, truePeakDb = 0.0f;   // largest reduction over the step
        float guard = 0.0f;                                     // 0..1
    };
    static constexpr double historyStepSeconds = 0.01;
    /** Copies up to `max` new points, oldest first; returns how many. */
    int readHistory (HistoryPoint* dest, int max) noexcept;

    /** The output's loudness (what leaves the plugin). */
    const dsp::LoudnessMeter& loudness() const noexcept { return outputLoudness; }
    void resetLoudness() noexcept { outputLoudness.requestReset(); loudnessHistory.clear(); }
    const dsp::LoudnessHistory& history() const noexcept { return loudnessHistory; }
    /** dB the bypassed (dry) signal is turned by when Match is on. */
    float matchGainDb() const noexcept { return matchDb.load(); }

private:
    void updateFromParameters() noexcept;
    void updateLatency();
    void processWet (float* left, float* right, int numSamples) noexcept;
    void resetProcessingPath() noexcept;
    void meterBypassed (const juce::AudioBuffer<float>&, int numChannels, int n) noexcept;
    void addHistory (int numSamples, float inMax, float outMax, const dsp::LimiterEngine::Meters&) noexcept;

    std::atomic<float>* param (const char* id) const { return apvts.getRawParameterValue (id); }
    bool on (const char* id) const noexcept { return param (id)->load() > 0.5f; }
    int choice (const char* id) const noexcept { return juce::roundToInt (param (id)->load()); }
    double value (const char* id) const noexcept { return param (id)->load(); }

    juce::AudioParameterBool* bypassParam = nullptr;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> inputGainSmoothed, matchGainSmoothed;
    juce::SmoothedValue<float> deltaSmoothed;
    dsp::BypassSwitch bypassSwitch;
    juce::AudioBuffer<float> dryBuffer;

    static constexpr int numOversamplers = 3;   // 2x, 4x, 8x
    std::array<std::unique_ptr<juce::dsp::Oversampling<float>>, numOversamplers> oversamplers;
    int oversamplingIndex = -1;  // 0 = 1x ... 3 = 8x
    juce::dsp::Oversampling<float>& oversampler() noexcept { return *oversamplers[(size_t) oversamplingIndex - 1]; }

    dsp::LatencyDelay dryDelay;       // base rate: the dry path waits for the wet one
    dsp::LatencyDelay oversampledPad; // oversampled rate: pads the filters' fractional latency
    dsp::LimiterEngine engine;
    dsp::LoudnessMeter outputLoudness, inputLoudness;
    dsp::LoudnessHistory loudnessHistory;   // output short-term, 10 a second (the radar)
    int historyStepLeft = 0, historyStep = 4800;
    void pushLoudness (int numSamples) noexcept;
    dsp::Dither dither;
    bool suspended = false;
    double currentSampleRate = 48000.0;
    std::atomic<float> matchDb { 0.0f };

    std::array<std::atomic<float>, 2> inPeak {}, outPeak {};
    std::atomic<float> clipMeter { 0.0f }, multibandMeter { 0.0f }, truePeakMeter { 0.0f }, guardMeter { 0.0f };
    std::array<std::atomic<float>, 4> bandMeters {};

    static constexpr int historyCapacity = 1024;
    std::array<HistoryPoint, historyCapacity> historyBuffer {};
    juce::AbstractFifo historyFifo { historyCapacity };
    HistoryPoint historyAccumulator;
    int historyCountdown = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ApexiqProcessor)
};

} // namespace apx
