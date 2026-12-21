#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <gtest/gtest.h>

#include <cmath>
#include <functional>
#include <numbers>
#include <set>
#include <vector>

using apx::ApexiqProcessor;

namespace
{
    constexpr double fs = 48000.0;
    constexpr int blockSize = 512;

    struct ProcessorTest : ::testing::Test
    {
        juce::ScopedJuceInitialiser_GUI init;
    };

    void setParam (ApexiqProcessor& p, const juce::String& id, float value)
    {
        auto* param = p.apvts.getParameter (id);
        ASSERT_NE (param, nullptr) << id;
        param->setValueNotifyingHost (param->convertTo0to1 (value));
    }

    /** Every stage off that changes the sound below the ceiling. */
    void transparent (ApexiqProcessor& p)
    {
        setParam (p, "col_char", 0.0f);
        setParam (p, "clip_on", 0.0f);
        setParam (p, "mb_on", 0.0f);
        setParam (p, "tr_on", 0.0f);
        setParam (p, "tp_knee", 0.0f);
    }

    /** A drum-like loop (kick, snare, hats over a bass line). */
    float loopSample (int n, juce::Random& random)
    {
        const auto beat = n % (int) (0.25 * fs);
        const auto kick = std::exp (-beat / (0.06 * fs)) * std::sin (2.0 * std::numbers::pi * (55.0 + 80.0 * std::exp (-beat / (0.01 * fs))) * beat / fs);
        const auto hat = std::exp (-(n % (int) (0.125 * fs)) / (0.01 * fs)) * (random.nextFloat() * 2.0 - 1.0);
        const auto snare = (n / (int) (0.25 * fs)) % 2 == 1 ? std::exp (-beat / (0.05 * fs)) * (0.6 * (random.nextFloat() * 2.0 - 1.0) + 0.5 * std::sin (2.0 * std::numbers::pi * 190.0 * beat / fs)) : 0.0;
        const auto bass = 0.2 * std::sin (2.0 * std::numbers::pi * 82.0 * n / fs);
        return (float) (0.5 * kick + 0.12 * hat + 0.3 * snare + bass);
    }

    /** Plays the loop through, `gainDb` hot; returns the output left channel. */
    std::vector<float> playLoop (ApexiqProcessor& p, double seconds, float gainDb = 0.0f, std::function<void()> onBlock = {})
    {
        p.prepareToPlay (fs, blockSize);
        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        juce::Random random (1);
        std::vector<float> out;
        const auto g = juce::Decibels::decibelsToGain (gainDb);
        for (int b = 0; b < (int) (seconds * fs) / blockSize; ++b)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                const auto x = g * loopSample (b * blockSize + i, random);
                buffer.setSample (0, i, x);
                buffer.setSample (1, i, 0.9f * x);
            }
            p.processBlock (buffer, midi);
            for (int i = 0; i < blockSize; ++i)
                out.push_back (buffer.getSample (0, i));
            if (onBlock)
                onBlock();
        }
        return out;
    }

    std::pair<std::vector<float>, std::vector<float>> renderSine (ApexiqProcessor& p, double seconds, float amp, int channels = 2)
    {
        p.prepareToPlay (fs, blockSize);
        juce::AudioBuffer<float> buffer (channels, blockSize);
        juce::MidiBuffer midi;
        std::vector<float> out, in;
        for (int start = 0; start < (int) (seconds * fs); start += blockSize)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                const auto x = amp * (float) std::sin (2.0 * std::numbers::pi * 1000.0 * (start + i) / fs);
                for (int ch = 0; ch < channels; ++ch)
                    buffer.setSample (ch, i, x);
                in.push_back (x);
            }
            p.processBlock (buffer, midi);
            for (int i = 0; i < blockSize; ++i)
                out.push_back (buffer.getSample (0, i));
        }
        return { out, in };
    }

    double alignmentError (ApexiqProcessor& p, const std::vector<float>& out, const std::vector<float>& in)
    {
        const auto lat = (size_t) p.getLatencySamples();
        double worst = 0.0;
        for (size_t i = (size_t) fs / 4; i < out.size(); ++i)
            worst = std::max (worst, (double) std::abs (out[i] - in[i - lat]));
        return worst;
    }

    double peakDb (const std::vector<float>& x, size_t from = 0)
    {
        double pk = 0.0;
        for (size_t i = from; i < x.size(); ++i)
            pk = std::max (pk, (double) std::abs (x[i]));
        return 20.0 * std::log10 (std::max (pk, 1e-9));
    }
}

TEST_F (ProcessorTest, HasTheMockupsParameters)
{
    ApexiqProcessor p;
    for (const char* id : { "in_gain", "gain", "ceiling", "character", "col_on", "col_char", "col_drive", "col_asym", "col_ag",
                            "clip_on", "clip_drive", "clip_knee", "clip_shape", "mb_on", "mb_depth", "mb_thr", "mb_x1", "mb_x2", "mb_x3",
                            "mb_a0", "mb_a1", "mb_a2", "mb_a3", "mb_link", "tp_on", "tp_look", "tp_knee", "tp_isp", "tp_relmode",
                            "tp_rel", "tp_safe", "tr_on", "tr_amt", "tr_sens", "tr_hold", "tr_focus", "proc", "link", "side_ofs",
                            "target", "cust_lufs", "dither", "nshape", "match", "os", "bypass" })
        EXPECT_NE (p.apvts.getParameter (id), nullptr) << id;
}

TEST_F (ProcessorTest, QuietSignalIsTheInputDelayedByTheLatencyAtEveryFactor)
{
    for (int os = 0; os < 4; ++os)
    {
        ApexiqProcessor p;
        transparent (p);
        setParam (p, "os", (float) os);
        auto [out, in] = renderSine (p, 1.0, 0.25f);
        EXPECT_LT (alignmentError (p, out, in), os == 0 ? 1.0e-5 : 2.0e-3) << "os " << os << " latency " << p.getLatencySamples();
    }
}

TEST_F (ProcessorTest, DefaultsToFourTimesOversamplingAndAMinusOneCeiling)
{
    ApexiqProcessor p;
    EXPECT_EQ (juce::roundToInt (p.apvts.getRawParameterValue ("os")->load()), 2);
    EXPECT_FLOAT_EQ (p.apvts.getRawParameterValue ("ceiling")->load(), -1.0f);
    // -12..+24 dB range: 0 dB round-trips through 1/3 normalised, which lands
    // within ~4e-7 dB of zero on some platforms (inaudible).
    EXPECT_NEAR (p.apvts.getRawParameterValue ("in_gain")->load(), 0.0f, 1.0e-5f);
    EXPECT_NEAR (p.apvts.getRawParameterValue ("gain")->load(), 0.0f, 1.0e-5f);
}

TEST_F (ProcessorTest, HotInputStaysUnderTheCeilingAtEveryFactor)
{
    for (int os = 0; os < 4; ++os)
    {
        ApexiqProcessor p;
        setParam (p, "os", (float) os);
        setParam (p, "gain", 12.0f);
        const auto out = playLoop (p, 3.0);
        EXPECT_LE (peakDb (out, (size_t) fs), -1.0 + 0.02) << "os " << os;   // sample peaks; the true peak is checked below
        EXPECT_GT (peakDb (out, (size_t) fs), -2.0) << "os " << os;
    }
}

TEST_F (ProcessorTest, TruePeakMeterShowsNoOversAtDefaults)
{
    ApexiqProcessor p;
    setParam (p, "gain", 12.0f);
    playLoop (p, 6.0);
    EXPECT_LE (p.loudness().truePeakMaxDb(), -1.0 + 0.1);
    EXPECT_GT (p.loudness().integratedLufs(), -20.0);
}

TEST_F (ProcessorTest, EveryStageTakesItsShare)
{
    ApexiqProcessor p;
    setParam (p, "gain", 14.0f);
    setParam (p, "clip_drive", 4.0f);
    float clip = 0, mb = 0, tp = 0;
    playLoop (p, 3.0, 0.0f, [&]
    {
        const auto m = p.takeMeters();
        clip = std::max (clip, m.clipDb);
        mb = std::max (mb, m.multibandDb);
        tp = std::max (tp, m.truePeakDb);
    });
    EXPECT_GT (clip, 0.5f);
    EXPECT_GT (mb, 0.5f);
    EXPECT_GT (tp, 0.1f);
}

TEST_F (ProcessorTest, MonoWorks)
{
    ApexiqProcessor p;
    p.setPlayConfigDetails (1, 1, fs, blockSize);
    transparent (p);
    auto [out, in] = renderSine (p, 1.0, 0.25f, 1);
    EXPECT_LT (alignmentError (p, out, in), 2.0e-3);
}

TEST_F (ProcessorTest, StateRoundTrips)
{
    ApexiqProcessor a, b;
    setParam (a, "ceiling", -0.3f);
    setParam (a, "cust_lufs", -9.5f);
    setParam (a, "col_char", 3.0f);
    juce::MemoryBlock state;
    a.getStateInformation (state);
    b.setStateInformation (state.getData(), (int) state.getSize());
    EXPECT_NEAR (b.apvts.getRawParameterValue ("ceiling")->load(), -0.3f, 1e-4);
    EXPECT_NEAR (b.apvts.getRawParameterValue ("cust_lufs")->load(), -9.5f, 1e-4);
    EXPECT_EQ (juce::roundToInt (b.apvts.getRawParameterValue ("col_char")->load()), 3);
}

TEST_F (ProcessorTest, BypassIsTheDelayedInputWhenMatchIsOff)
{
    ApexiqProcessor p;
    setParam (p, "match", 0.0f);
    setParam (p, "gain", 10.0f);
    setParam (p, "bypass", 1.0f);
    auto [out, in] = renderSine (p, 1.0, 0.5f);
    EXPECT_LT (alignmentError (p, out, in), 1.0e-5);
}

TEST_F (ProcessorTest, MatchedBypassPlaysAtTheProcessedLoudness)
{
    ApexiqProcessor p;
    setParam (p, "gain", 10.0f);
    playLoop (p, 5.0, -12.0f);
    const auto processed = p.loudness().shortTermLufs();
    // Bypass without re-preparing (as a host does), keep playing.
    setParam (p, "bypass", 1.0f);
    juce::AudioBuffer<float> buffer (2, blockSize);
    juce::MidiBuffer midi;
    juce::Random random (1);
    const auto g = juce::Decibels::decibelsToGain (-12.0f);
    for (int b = 0; b < (int) (4.0 * fs) / blockSize; ++b)
    {
        for (int i = 0; i < blockSize; ++i)
        {
            const auto x = g * loopSample (b * blockSize + i, random);
            buffer.setSample (0, i, x);
            buffer.setSample (1, i, 0.9f * x);
        }
        p.processBlock (buffer, midi);
    }
    EXPECT_GT (p.matchGainDb(), 3.0f);
    EXPECT_NEAR (p.loudness().shortTermLufs(), processed, 1.0);
}

TEST_F (ProcessorTest, DeltaIsWhatTheChainTakesAway)
{
    ApexiqProcessor p;
    setParam (p, "delta", 1.0f);
    setParam (p, "in_gain", 0.0f);
    transparent (p);
    auto [out, in] = renderSine (p, 1.0, 0.25f);   // nothing to limit: the delta is silence
    EXPECT_LT (peakDb (out, (size_t) fs / 2), -80.0);
}

TEST_F (ProcessorTest, EditorOpensRendersAndShowsEveryParameter)
{
    ApexiqProcessor p;
    setParam (p, "gain", 10.0f);
    std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
    ASSERT_NE (editor, nullptr);
    auto* ed = dynamic_cast<apx::ApexiqEditor*> (editor.get());
    ASSERT_NE (ed, nullptr);
    std::set<juce::String> shown;
    for (const auto& c : ed->controls())
    {
        EXPECT_TRUE (editor->getLocalBounds().contains (c.component->getBounds())) << c.paramId.toStdString();
        shown.insert (c.paramId);
    }
    for (auto* param : p.getParameters())
    {
        const auto id = dynamic_cast<juce::RangedAudioParameter*> (param)->getParameterID();
        EXPECT_TRUE (shown.count (id) > 0) << id.toStdString();
    }

    int ticks = 0;
    playLoop (p, 4.0, 0.0f, [&] { if (++ticks % 3 == 0) ed->timerCallbackForTests(); });
    auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f);
    EXPECT_EQ (image.getWidth(), apx::ApexiqEditor::width);
    // Set SH_SNAPSHOT=/path/to/file.png to look at the result.
    if (auto path = juce::SystemStats::getEnvironmentVariable ("SH_SNAPSHOT", {}); path.isNotEmpty())
    {
        juce::File file (path);
        file.deleteFile();
        juce::FileOutputStream out (file);
        juce::PNGImageFormat().writeImageToStream (image, out);
    }

    // The radar view paints too (SH_SNAPSHOT_RADAR=file.png to look at it).
    ed->setRadarForTests (true);
    playLoop (p, 20.0, 0.0f, [&] { if (++ticks % 3 == 0) ed->timerCallbackForTests(); });
    auto radarImage = editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f);
    EXPECT_EQ (radarImage.getWidth(), apx::ApexiqEditor::width);
    if (auto path = juce::SystemStats::getEnvironmentVariable ("SH_SNAPSHOT_RADAR", {}); path.isNotEmpty())
    {
        juce::File file (path);
        file.deleteFile();
        juce::FileOutputStream out (file);
        juce::PNGImageFormat().writeImageToStream (radarImage, out);
    }
}

TEST_F (ProcessorTest, LoudnessHistoryRecordsTenPointsASecond)
{
    // The radar's history lives in the processor (it survives closing the window).
    ApexiqProcessor p;
    playLoop (p, 5.0);
    const auto n = p.history().size();
    EXPECT_GE (n, 49u);
    EXPECT_LE (n, 51u);
    std::vector<float> points (100);
    std::uint64_t first = 0;
    const auto got = p.history().readLatest (points.data(), 100, first);
    EXPECT_EQ ((std::uint64_t) got, n);
    EXPECT_GT (points[(size_t) got - 1], -40.0f);   // the loop is measured
    p.resetLoudness();
    EXPECT_EQ (p.history().size(), 0u);
}

TEST_F (ProcessorTest, InactiveControlsAreGreyedOut)
{
    ApexiqProcessor p;
    std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
    auto* ed = dynamic_cast<apx::ApexiqEditor*> (editor.get());
    ASSERT_NE (ed, nullptr);
    auto enabled = [&] (const char* id)
    {
        for (const auto& c : ed->controls())
            if (c.paramId == id)
                return c.component->isEnabled();
        ADD_FAILURE() << id;
        return false;
    };
    ed->timerCallbackForTests();
    EXPECT_FALSE (enabled ("side_ofs"));    // Stereo
    EXPECT_FALSE (enabled ("tp_rel"));      // Auto release
    EXPECT_TRUE (enabled ("mb_depth"));
    setParam (p, "proc", 1.0f);
    setParam (p, "tp_relmode", 1.0f);
    setParam (p, "mb_on", 0.0f);
    ed->timerCallbackForTests();
    EXPECT_TRUE (enabled ("side_ofs"));
    EXPECT_TRUE (enabled ("tp_rel"));
    EXPECT_FALSE (enabled ("mb_depth"));
}
