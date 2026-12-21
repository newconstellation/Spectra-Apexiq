#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace apx
{

namespace
{
    constexpr double rampSeconds = 0.02;
    constexpr int stateVersion = 1;

    void storeMax (std::atomic<float>& a, float v) noexcept
    {
        auto cur = a.load (std::memory_order_relaxed);
        while (v > cur && ! a.compare_exchange_weak (cur, v, std::memory_order_relaxed)) {}
    }

    float peakOf (const float* data, int n) noexcept
    {
        const auto r = juce::FloatVectorOperations::findMinAndMax (data, n);
        return juce::jmax (r.getEnd(), -r.getStart());
    }
}

ApexiqProcessor::ApexiqProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMS", createParameterLayout())
{
    bypassParam = dynamic_cast<juce::AudioParameterBool*> (apvts.getParameter (ids::bypass));
    using OS = juce::dsp::Oversampling<float>;
    for (size_t i = 0; i < oversamplers.size(); ++i)
        // Max-quality linear-phase FIR (the family default). Not JUCE's
        // integer-latency option: updateLatency() pads the fraction exactly.
        oversamplers[i] = std::make_unique<OS> (2, i + 1, OS::filterHalfBandFIREquiripple, true, false);
}

bool ApexiqProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::stereo() && out != juce::AudioChannelSet::mono())
        return false;
    return layouts.getMainInputChannelSet() == out;
}

void ApexiqProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;
    inputGainSmoothed.reset (sampleRate, rampSeconds);
    matchGainSmoothed.reset (sampleRate, 0.05);
    deltaSmoothed.reset (sampleRate, rampSeconds);
    inputGainSmoothed.setCurrentAndTargetValue (juce::Decibels::decibelsToGain ((float) value (ids::inputGain)));
    matchGainSmoothed.setCurrentAndTargetValue (1.0f);
    deltaSmoothed.setCurrentAndTargetValue (on (ids::delta) ? 1.0f : 0.0f);
    bypassSwitch.prepare (sampleRate, bypassParam->get());

    const auto maxBlock = juce::jmax (1, samplesPerBlock);
    dryBuffer.setSize (2, maxBlock);
    int maxLatency = dsp::LimiterEngine::latency (sampleRate, 1);
    for (size_t i = 0; i < oversamplers.size(); ++i)
    {
        auto& os = oversamplers[i];
        os->initProcessing ((size_t) maxBlock);
        os->reset();
        maxLatency = juce::jmax (maxLatency, (int) std::ceil (os->getLatencyInSamples())
                                                 + dsp::LimiterEngine::latency (sampleRate, 1 << (i + 1)));
    }
    dryDelay.prepare (maxLatency + 1);
    oversampledPad.prepare (8);
    outputLoudness.prepare (sampleRate);
    historyStep = juce::jmax (1, juce::roundToInt (sampleRate * 0.1));
    historyStepLeft = historyStep;
    inputLoudness.prepare (sampleRate);
    dither.reset();
    oversamplingIndex = -1;
    suspended = false;

    updateLatency();
    updateFromParameters();
    engine.snap();
}

void ApexiqProcessor::updateLatency()
{
    const auto index = juce::jlimit (0, numOversamplers, choice (ids::oversampling));
    if (index == oversamplingIndex)
        return;
    oversamplingIndex = index;
    const auto factor = 1 << index;

    // The filters' latency can end in a fraction of a base-rate sample; that
    // fraction is whole oversampled samples, padded at the oversampled rate.
    int latency = 0, pad = 0;
    if (index > 0)
    {
        const auto raw = (double) oversampler().getLatencyInSamples();
        latency = (int) std::ceil (raw - 1.0e-6);
        pad = juce::roundToInt ((latency - raw) * factor);
        oversampler().reset();
    }
    oversampledPad.setDelay (pad);
    oversampledPad.reset();
    engine.prepare (currentSampleRate, factor);
    updateFromParameters();
    engine.snap();
    latency += dsp::LimiterEngine::latency (currentSampleRate, factor);
    dryDelay.setDelay (latency);
    setLatencySamples (latency);
    bypassSwitch.setLatency (latency);
}

void ApexiqProcessor::reset()
{
    for (auto& os : oversamplers)
        os->reset();
    dryDelay.reset();
    oversampledPad.reset();
    engine.reset();
    dither.reset();
}

void ApexiqProcessor::updateFromParameters() noexcept
{
    using E = dsp::LimiterEngine;
    E::Settings s;
    s.ceilingDb = value (ids::ceiling);
    s.character = value (ids::character) / 100.0;
    s.driveDb = value (ids::gain);

    s.colourOn = on (ids::colourOn);
    s.tone = static_cast<E::Tone> (juce::jlimit (0, 4, choice (ids::colourTone)));
    s.colourDriveDb = value (ids::colourDrive);
    s.asymmetry = value (ids::colourAsym) / 100.0;
    s.colourAutoGain = on (ids::colourAutoGain);

    s.clipOn = on (ids::clipOn);
    s.clipDriveDb = value (ids::clipDrive);
    s.clipKnee = 1.0 - std::pow (10.0, -value (ids::clipKnee) / 20.0);   // dB -> fraction of the threshold
    s.clipShape = static_cast<dsp::Clipper::Shape> (juce::jlimit (0, 2, choice (ids::clipShape)));

    s.multibandOn = on (ids::mbOn);
    s.depth = value (ids::mbDepth) / 100.0;
    s.multibandThresholdDb = value (ids::mbThreshold);
    s.crossovers = { value (ids::mbX1), value (ids::mbX2), value (ids::mbX3) };
    s.bandAmount = { value (ids::mbAmount0) / 100.0, value (ids::mbAmount1) / 100.0,
                     value (ids::mbAmount2) / 100.0, value (ids::mbAmount3) / 100.0 };
    s.bandLink = value (ids::mbLink) / 100.0;
    s.solo = choice (ids::mbSolo) - 1;

    s.truePeakOn = on (ids::tpOn);
    s.lookaheadMs = value (ids::lookahead);
    s.kneeDb = value (ids::tpKnee);
    s.truePeakDetect = choice (ids::tpDetect) == 1;
    s.manualRelease = choice (ids::tpRelMode) == 1;
    s.releaseMs = value (ids::tpRelease);

    s.guardOn = on (ids::guardOn);
    s.guardAmount = value (ids::guardAmount) / 100.0;
    s.sensitivity = value (ids::guardSens);
    s.holdMs = value (ids::guardHold);
    s.guardPerBand = choice (ids::guardFocus) == 1;

    s.midSide = choice (ids::processing) == 1;
    s.link = value (ids::link) / 100.0;
    s.sideOffsetDb = value (ids::sideOffset);
    engine.setSettings (s);

    const auto d = choice (ids::dither);
    dither.setBits (d == 1 ? 24 : d == 2 ? 16 : 0);
    dither.setShape (static_cast<dsp::Dither::Shape> (juce::jlimit (0, 2, choice (ids::noiseShape))));
    outputLoudness.setOverLevel (s.ceilingDb);

    inputGainSmoothed.setTargetValue (juce::Decibels::decibelsToGain ((float) value (ids::inputGain)));
    deltaSmoothed.setTargetValue (on (ids::delta) ? 1.0f : 0.0f);
    bypassSwitch.setBypassed (bypassParam->get());
}

void ApexiqProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const auto numIn = getTotalNumInputChannels();
    for (auto ch = numIn; ch < getTotalNumOutputChannels(); ++ch)
        buffer.clear (ch, 0, buffer.getNumSamples());
    const auto numChannels = juce::jmin (numIn, 2);
    if (numChannels == 0 || buffer.getNumSamples() == 0)
        return;

    updateLatency();
    updateFromParameters();
    const bool stereo = numChannels == 2;

    // Match: the bypassed (dry) signal plays at the processed loudness. The
    // gain is measured while processing and frozen while bypassed.
    const bool matching = on (ids::match);
    if (! bypassParam->get())
    {
        const auto outSt = outputLoudness.shortTermLufs(), inSt = inputLoudness.shortTermLufs();
        if (outSt > -70.0f && inSt > -70.0f)
            matchDb.store (juce::jlimit (-24.0f, 24.0f, outSt - inSt));
    }
    matchGainSmoothed.setTargetValue (matching ? juce::Decibels::decibelsToGain (matchDb.load()) : 1.0f);

    if (bypassSwitch.isFullyBypassed())
    {
        suspended = true;
        const auto n = buffer.getNumSamples();
        inputGainSmoothed.skip (n);
        deltaSmoothed.skip (n);
        for (int ch = 0; ch < numChannels; ++ch)
            dryDelay.process (ch, buffer.getWritePointer (ch), n);
        for (int i = 0; i < n; ++i)
        {
            const auto g = matchGainSmoothed.getNextValue();
            for (int ch = 0; ch < numChannels; ++ch)
                buffer.getWritePointer (ch)[i] *= g;
        }
        meterBypassed (buffer, numChannels, n);
        return;
    }
    if (suspended)
    {
        resetProcessingPath();
        bypassSwitch.processingRestarted();
        suspended = false;
    }

    const auto chunk = dryBuffer.getNumSamples();
    for (int start = 0; start < buffer.getNumSamples();)
    {
        const auto n = juce::jmin (chunk, buffer.getNumSamples() - start);
        float* left = buffer.getWritePointer (0, start);
        float* right = stereo ? buffer.getWritePointer (1, start) : nullptr;
        for (int ch = 0; ch < numChannels; ++ch)
            dryBuffer.copyFrom (ch, 0, buffer, ch, start, n);
        inputLoudness.process (dryBuffer.getReadPointer (0), stereo ? dryBuffer.getReadPointer (1) : nullptr, n);

        float inL = 0.0f, inR = 0.0f;
        // Delta compares against the driven input: trim times Gain.
        const auto driveGain = juce::Decibels::decibelsToGain ((float) value (ids::gain));
        float lastGain = 1.0f;
        for (int i = 0; i < n; ++i)
        {
            const auto g = inputGainSmoothed.getNextValue();
            lastGain = g * driveGain;
            left[i] *= g;
            inL = juce::jmax (inL, std::abs (left[i]));
            if (stereo)
            {
                right[i] *= g;
                inR = juce::jmax (inR, std::abs (right[i]));
            }
        }
        storeMax (inPeak[0], inL);
        storeMax (inPeak[1], stereo ? inR : inL);

        processWet (left, right, n);
        engine.processFinal (left, right, n);

        // Final clip: a hard stop at the ceiling after the down-sampling filter.
        if (on (ids::safetyClip))
        {
            const auto c = juce::Decibels::decibelsToGain ((float) value (ids::ceiling));
            juce::FloatVectorOperations::clip (left, left, -c, c, n);
            if (stereo)
                juce::FloatVectorOperations::clip (right, right, -c, c, n);
        }

        for (int ch = 0; ch < numChannels; ++ch)
            dryDelay.process (ch, dryBuffer.getWritePointer (ch), n);
        const float* dryL = dryBuffer.getReadPointer (0);
        const float* dryR = stereo ? dryBuffer.getReadPointer (1) : nullptr;

        for (int i = 0; i < n; ++i)
        {
            float wet, dry;
            bypassSwitch.next (wet, dry);
            const auto d = deltaSmoothed.getNextValue();
            const auto match = matchGainSmoothed.getNextValue();
            // Delta: what the chain took away from the driven input (the dry path is already aligned).
            const auto l = left[i];
            left[i] = wet * ((1.0f - d) * l + d * (lastGain * dryL[i] - l)) + dry * match * dryL[i];
            if (stereo)
            {
                const auto r = right[i];
                right[i] = wet * ((1.0f - d) * r + d * (lastGain * dryR[i] - r)) + dry * match * dryR[i];
            }
        }

        if (! on (ids::delta))
            for (int ch = 0; ch < numChannels; ++ch)
                dither.process (buffer.getWritePointer (ch, start), ch, n);

        outputLoudness.process (left, right, n);
        pushLoudness (n);
        storeMax (outPeak[0], peakOf (left, n));
        storeMax (outPeak[1], stereo ? peakOf (right, n) : peakOf (left, n));

        const auto m = engine.takeMeters();
        addHistory (n, juce::jmax (inL, inR) * driveGain, juce::jmax (peakOf (left, n), stereo ? peakOf (right, n) : 0.0f), m);
        storeMax (clipMeter, (float) m.clip);
        storeMax (multibandMeter, (float) m.multiband);
        storeMax (truePeakMeter, (float) m.truePeak);
        storeMax (guardMeter, (float) m.guard);
        for (size_t b = 0; b < 4; ++b)
            storeMax (bandMeters[b], (float) m.band[b]);
        start += n;
    }
}

void ApexiqProcessor::pushLoudness (int numSamples) noexcept
{
    historyStepLeft -= numSamples;
    while (historyStepLeft <= 0)
    {
        loudnessHistory.push (outputLoudness.shortTermLufs());
        historyStepLeft += historyStep;
    }
}

void ApexiqProcessor::meterBypassed (const juce::AudioBuffer<float>& buffer, int numChannels, int n) noexcept
{
    const float* l = buffer.getReadPointer (0);
    const float* r = numChannels > 1 ? buffer.getReadPointer (1) : nullptr;
    outputLoudness.process (l, r, n);
    pushLoudness (n);
    const auto pl = peakOf (l, n), pr = r != nullptr ? peakOf (r, n) : pl;
    storeMax (inPeak[0], pl);
    storeMax (inPeak[1], pr);
    storeMax (outPeak[0], pl);
    storeMax (outPeak[1], pr);
    addHistory (n, juce::jmax (pl, pr), juce::jmax (pl, pr), {});
}

void ApexiqProcessor::addHistory (int numSamples, float inMax, float outMax, const dsp::LimiterEngine::Meters& m) noexcept
{
    auto& a = historyAccumulator;
    const auto toDb = [] (float x) { return juce::Decibels::gainToDecibels (x, -120.0f); };
    a.inDb = juce::jmax (a.inDb, toDb (inMax));
    a.outDb = juce::jmax (a.outDb, toDb (outMax));
    a.clipDb = juce::jmax (a.clipDb, (float) m.clip);
    a.multibandDb = juce::jmax (a.multibandDb, (float) m.multiband);
    a.truePeakDb = juce::jmax (a.truePeakDb, (float) m.truePeak);
    a.guard = juce::jmax (a.guard, (float) m.guard);
    if (historyCountdown <= 0)
        historyCountdown = juce::jmax (1, juce::roundToInt (historyStepSeconds * currentSampleRate));
    historyCountdown -= numSamples;
    if (historyCountdown > 0)
        return;
    const auto scope = historyFifo.write (1);   // full (editor closed): the point is dropped
    if (scope.blockSize1 > 0)
        historyBuffer[(size_t) scope.startIndex1] = a;
    a = {};
}

int ApexiqProcessor::readHistory (HistoryPoint* dest, int max) noexcept
{
    const auto scope = historyFifo.read (juce::jmin (max, historyFifo.getNumReady()));
    int n = 0;
    for (int i = 0; i < scope.blockSize1; ++i)
        dest[n++] = historyBuffer[(size_t) (scope.startIndex1 + i)];
    for (int i = 0; i < scope.blockSize2; ++i)
        dest[n++] = historyBuffer[(size_t) (scope.startIndex2 + i)];
    return n;
}

void ApexiqProcessor::processWet (float* left, float* right, int numSamples) noexcept
{
    if (oversamplingIndex == 0)
    {
        engine.process (left, right, numSamples);
        return;
    }
    float* channels[2] = { left, right };
    juce::dsp::AudioBlock<float> block (channels, right != nullptr ? 2u : 1u, (size_t) numSamples);
    auto& os = oversampler();
    auto up = os.processSamplesUp (block);
    for (size_t ch = 0; ch < up.getNumChannels(); ++ch)
        oversampledPad.process ((int) ch, up.getChannelPointer (ch), (int) up.getNumSamples());
    engine.process (up.getChannelPointer (0), up.getNumChannels() > 1 ? up.getChannelPointer (1) : nullptr,
                    (int) up.getNumSamples());
    os.processSamplesDown (block);
}

void ApexiqProcessor::resetProcessingPath() noexcept
{
    if (oversamplingIndex > 0)
        oversampler().reset();
    oversampledPad.reset();
    engine.reset();
    engine.snap();
}

ApexiqProcessor::Meters ApexiqProcessor::takeMeters() noexcept
{
    Meters m;
    for (size_t c = 0; c < 2; ++c)
    {
        m.in[c] = inPeak[c].exchange (0.0f);
        m.out[c] = outPeak[c].exchange (0.0f);
    }
    m.clipDb = clipMeter.exchange (0.0f);
    m.multibandDb = multibandMeter.exchange (0.0f);
    m.truePeakDb = truePeakMeter.exchange (0.0f);
    m.guard = guardMeter.exchange (0.0f);
    for (size_t b = 0; b < 4; ++b)
        m.bandDb[b] = bandMeters[b].exchange (0.0f);
    return m;
}

juce::AudioProcessorEditor* ApexiqProcessor::createEditor() { return new ApexiqEditor (*this); }

void ApexiqProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("stateVersion", stateVersion, nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void ApexiqProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

} // namespace apx

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new apx::ApexiqProcessor();
}
