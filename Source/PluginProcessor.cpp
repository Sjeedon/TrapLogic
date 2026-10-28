#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    constexpr double twoPi = juce::MathConstants<double>::twoPi;
    constexpr float butterworthQ = 0.70710678f;
    constexpr float maxResonanceQ = 10.0f;

    // 0 holds the raw peak (it clips). 1 flattens it. In between, the peak
    // still rises with the knob. 0.5 keeps a square fundamental on the cutoff
    // under full scale at Level 1: uncompensated peak is about
    // outputGain * Q * 4/pi ≈ 2.55, and sqrt(Qmin/Q) brings that to ≈ 0.68.
    constexpr float resonanceCompensationExponent = 0.5f;

    // Knob 0 is a flat Butterworth low-pass. Knob 1 is a strong, still-stable peak.
    float resonanceToQ (float resonance) noexcept
    {
        const float t = juce::jlimit (0.0f, 1.0f, resonance);
        return butterworthQ * std::pow (maxResonanceQ / butterworthQ, t);
    }

    float resonanceMakeup (float resonance) noexcept
    {
        const float qNorm = resonanceToQ (resonance) / butterworthQ;
        return std::pow (qNorm, -resonanceCompensationExponent);
    }
}

MySynthAudioProcessor::MySynthAudioProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "TrapLogicParams", createParameterLayout())
{
    oscWaveformParam     = apvts.getRawParameterValue (paramOscWaveform);
    oscTuneParam         = apvts.getRawParameterValue (paramOscTune);
    oscLevelParam        = apvts.getRawParameterValue (paramOscLevel);
    filterCutoffParam    = apvts.getRawParameterValue (paramFilterCutoff);
    filterResonanceParam = apvts.getRawParameterValue (paramFilterResonance);

    apvts.state.setProperty ("stateVersion", stateVersion, nullptr);
}

MySynthAudioProcessor::~MySynthAudioProcessor() = default;

juce::AudioProcessorValueTreeState::ParameterLayout MySynthAudioProcessor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    params.push_back (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { paramOscWaveform, 1 },
        "Osc Waveform",
        juce::StringArray { "Sine", "Saw", "Square", "Triangle" },
        0));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { paramOscTune, 1 },
        "Osc Tune",
        juce::NormalisableRange<float> (-12.0f, 12.0f, 0.01f),
        0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("st")));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { paramOscLevel, 1 },
        "Osc Level",
        juce::NormalisableRange<float> (0.0f, 1.0f, 0.001f),
        0.75f));

    // Equal Hz per octave from 20 Hz to 20 kHz. Normalised 0.5 sits at ~632 Hz.
    auto cutoffRange = juce::NormalisableRange<float> (
        20.0f, 20000.0f,
        [] (float start, float end, float normalised)
        {
            return start * std::pow (end / start, normalised);
        },
        [] (float start, float end, float value)
        {
            if (value <= start || end <= start)
                return 0.0f;

            return std::log (value / start) / std::log (end / start);
        },
        [] (float start, float end, float value)
        {
            return juce::jlimit (start, end, value);
        });

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { paramFilterCutoff, 1 },
        "Filter Cutoff",
        cutoffRange,
        8000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { paramFilterResonance, 1 },
        "Filter Resonance",
        juce::NormalisableRange<float> (0.0f, 1.0f),
        0.2f));

    return { params.begin(), params.end() };
}

const juce::String MySynthAudioProcessor::getName() const
{
    return JucePlugin_Name;
}

bool MySynthAudioProcessor::acceptsMidi() const
{
    return true;
}

bool MySynthAudioProcessor::producesMidi() const
{
    return false;
}

bool MySynthAudioProcessor::isMidiEffect() const
{
    return false;
}

double MySynthAudioProcessor::getTailLengthSeconds() const
{
    // The amplitude ramp is only a few milliseconds, but a resonant low-pass
    // can ring after the oscillator has gone quiet.
    return (double) filterTailSeconds;
}

int MySynthAudioProcessor::getNumPrograms()
{
    return 1;
}

int MySynthAudioProcessor::getCurrentProgram()
{
    return 0;
}

void MySynthAudioProcessor::setCurrentProgram (int /*index*/)
{
}

const juce::String MySynthAudioProcessor::getProgramName (int /*index*/)
{
    return "Default Preset";
}

void MySynthAudioProcessor::changeProgramName (int /*index*/, const juce::String& /*newName*/)
{
}

void MySynthAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate > 0.0 ? sampleRate : 44100.0;

    startAmpRampAfterBypass = false;
    ampEnvelope.reset (currentSampleRate, (double) clicklessSeconds);
    levelSmoothed.reset (currentSampleRate, (double) paramSmoothSeconds);
    tuneSmoothed.reset (currentSampleRate, (double) paramSmoothSeconds);
    cutoffSmoothed.reset (currentSampleRate, (double) paramSmoothSeconds);
    resonanceSmoothed.reset (currentSampleRate, (double) paramSmoothSeconds);

    const float level = oscLevelParam != nullptr ? oscLevelParam->load() : 0.75f;
    const float tune = oscTuneParam != nullptr ? oscTuneParam->load() : 0.0f;
    const float cutoff = filterCutoffParam != nullptr ? filterCutoffParam->load() : 8000.0f;
    const float resonance = filterResonanceParam != nullptr ? filterResonanceParam->load() : 0.2f;

    levelSmoothed.setCurrentAndTargetValue (level);
    tuneSmoothed.setCurrentAndTargetValue (tune);
    cutoffSmoothed.setCurrentAndTargetValue (juce::jmax (20.0f, cutoff));
    resonanceSmoothed.setCurrentAndTargetValue (resonance);
    ampEnvelope.setCurrentAndTargetValue (noteIsOn.load() ? 1.0f : 0.0f);

    updatePhaseIncrement (tuneSmoothed.getCurrentValue());

    juce::dsp::ProcessSpec spec;
    spec.sampleRate = currentSampleRate;
    spec.maximumBlockSize = (juce::uint32) juce::jmax (1, samplesPerBlock);
    spec.numChannels = 1;

    lowpassFilter.prepare (spec);
    lowpassFilter.setType (juce::dsp::StateVariableTPTFilterType::lowpass);
    appliedCutoffHz = -1.0f;
    appliedResonance = -1.0f;
    updateLowpass (cutoffSmoothed.getCurrentValue(), resonanceSmoothed.getCurrentValue());
}

void MySynthAudioProcessor::releaseResources()
{
    lowpassFilter.reset();
}

void MySynthAudioProcessor::reset()
{
    clearHeldNotes();
    currentNote = -1;
    currentVelocity = 0.0f;
    noteIsOn.store (false, std::memory_order_relaxed);
    phase = 0.0;
    phaseIncrement = 0.0;
    ampEnvelope.setCurrentAndTargetValue (0.0f);
    startAmpRampAfterBypass = false;
    lowpassFilter.reset();
    outputPeak.store (0.0f, std::memory_order_relaxed);
}

bool MySynthAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::mono()
        && layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo())
        return false;

    if (layouts.getMainInputChannelSet() != juce::AudioChannelSet::disabled())
        return false;

    return true;
}

void MySynthAudioProcessor::updatePhaseIncrement (float tuneSemitones)
{
    if (currentNote < 0 || currentSampleRate <= 0.0)
    {
        phaseIncrement = 0.0;
        return;
    }

    const double baseHz = juce::MidiMessage::getMidiNoteInHertz (currentNote);
    currentFrequency = baseHz * std::exp2 ((double) tuneSemitones / 12.0);
    phaseIncrement = (twoPi * currentFrequency) / currentSampleRate;
}

float MySynthAudioProcessor::sanitiseCutoff (float cutoffHz) const noexcept
{
    // StateVariableTPTFilter requires 0 < cutoff < Nyquist. Stay a little
    // under Nyquist so the coefficient tan() stays finite.
    const float upper = juce::jmax (21.0f, (float) (currentSampleRate * 0.49));
    return juce::jlimit (20.0f, upper, cutoffHz);
}

void MySynthAudioProcessor::updateLowpass (float cutoffHz, float resonance)
{
    const float safeCutoff = sanitiseCutoff (cutoffHz);
    const float safeResonance = juce::jlimit (0.0f, 1.0f, resonance);

    if (juce::approximatelyEqual (safeCutoff, appliedCutoffHz)
        && juce::approximatelyEqual (safeResonance, appliedResonance))
        return;

    appliedCutoffHz = safeCutoff;
    appliedResonance = safeResonance;
    lowpassFilter.setCutoffFrequency (safeCutoff);
    lowpassFilter.setResonance (resonanceToQ (safeResonance));
}

float MySynthAudioProcessor::polyBLEP (double t, double dt) noexcept
{
    if (dt <= 0.0)
        return 0.0f;

    if (t < dt)
    {
        t /= dt;
        return (float) (t + t - t * t - 1.0);
    }

    if (t > 1.0 - dt)
    {
        t = (t - 1.0) / dt;
        return (float) (t * t + t + t + 1.0);
    }

    return 0.0f;
}

double MySynthAudioProcessor::integratedPolyBLEP (double t, double dt) noexcept
{
    if (dt <= 0.0)
        return 0.0;

    // Antiderivative of polyBLEP, joined across the wrap so the correction
    // stays next to the discontinuity instead of leaving a DC pedestal.
    if (t < dt)
    {
        const double u = t / dt;
        const double u2 = u * u;
        return dt * ((1.0 / 3.0) + u2 - (u2 * u) / 3.0 - u);
    }

    if (t > 1.0 - dt)
    {
        const double u1 = (t - 1.0) / dt + 1.0;
        return dt * (u1 * u1 * u1) / 3.0;
    }

    return 0.0;
}

float MySynthAudioProcessor::renderOscillatorSample (double phaseRadians,
                                                     double phaseIncrementRadians,
                                                     int waveformIndex) noexcept
{
    const double t = phaseRadians / twoPi; // 0..1
    const double dt = phaseIncrementRadians / twoPi;

    switch (waveformIndex)
    {
        case 1: // Saw (PolyBLEP)
            return (float) (2.0 * t - 1.0) - polyBLEP (t, dt);

        case 2: // Square (PolyBLEP)
        {
            float value = t < 0.5 ? 1.0f : -1.0f;
            value += polyBLEP (t, dt);
            value -= polyBLEP (std::fmod (t + 0.5, 1.0), dt);
            return value;
        }

        case 3: // Triangle, integral of the PolyBLEP square (PolyBLAMP corners)
        {
            // PolyBLEP cancels a step. These corners are slope breaks (±8),
            // so a PolyBLEP term spikes them to about ±1.5. Integrate the
            // square's residual instead: d(tri)/dt = 4 * square(±1).
            const double naive = t < 0.5 ? (4.0 * t - 1.0) : (3.0 - 4.0 * t);

            if (dt <= 0.0 || dt >= 0.5)
                return (float) naive;

            const double blamp = 4.0 * integratedPolyBLEP (t, dt)
                               - 4.0 * integratedPolyBLEP (std::fmod (t + 0.5, 1.0), dt);
            return (float) (naive + blamp);
        }

        case 0: // Sine
        default:
            return (float) std::sin (phaseRadians);
    }
}

void MySynthAudioProcessor::clearHeldNotes()
{
    heldNoteCount = 0;
}

void MySynthAudioProcessor::pushNote (int noteNumber, float velocity)
{
    for (int i = 0; i < heldNoteCount; ++i)
    {
        if (heldNotes[i].noteNumber == noteNumber)
        {
            for (int j = i + 1; j < heldNoteCount; ++j)
                heldNotes[j - 1] = heldNotes[j];

            --heldNoteCount;
            break;
        }
    }

    if (heldNoteCount == maxHeldNotes)
    {
        for (int i = 1; i < heldNoteCount; ++i)
            heldNotes[i - 1] = heldNotes[i];

        --heldNoteCount;
    }

    heldNotes[heldNoteCount++] = { noteNumber, velocity };
}

void MySynthAudioProcessor::popNote (int noteNumber)
{
    for (int i = 0; i < heldNoteCount; ++i)
    {
        if (heldNotes[i].noteNumber == noteNumber)
        {
            for (int j = i + 1; j < heldNoteCount; ++j)
                heldNotes[j - 1] = heldNotes[j];

            --heldNoteCount;
            break;
        }
    }
}

void MySynthAudioProcessor::silenceAllVoices()
{
    clearHeldNotes();
    currentNote = -1;
    currentVelocity = 0.0f;
    phaseIncrement = 0.0;
    noteIsOn.store (false, std::memory_order_relaxed);
    // Snap the amp. A 5 ms fade would re-excite a high-Q filter after the reset.
    ampEnvelope.setCurrentAndTargetValue (0.0f);
    lowpassFilter.reset();
}

void MySynthAudioProcessor::refreshVoiceFromStack (bool resetPhase)
{
    if (heldNoteCount <= 0)
    {
        // Keep pitch/velocity through the clickless release tail.
        noteIsOn.store (false, std::memory_order_relaxed);
        ampEnvelope.setTargetValue (0.0f);
        return;
    }

    const auto& top = heldNotes[heldNoteCount - 1];
    currentNote = top.noteNumber;
    currentVelocity = top.velocity;
    noteIsOn.store (true, std::memory_order_relaxed);
    ampEnvelope.setTargetValue (1.0f);

    if (resetPhase)
        phase = 0.0;

    updatePhaseIncrement (tuneSmoothed.getCurrentValue());
}

void MySynthAudioProcessor::handleMidiEvent (const juce::MidiMessage& message)
{
    if (message.isNoteOn())
    {
        // Filter state is left running so a legato note does not click.
        const float velocity = juce::jlimit (0.0f, 1.0f, message.getFloatVelocity());
        pushNote (message.getNoteNumber(), velocity > 0.0f ? velocity : 1.0f);
        refreshVoiceFromStack (true);
    }
    else if (message.isNoteOff())
    {
        popNote (message.getNoteNumber());
        refreshVoiceFromStack (false);
    }
    else if (message.isAllNotesOff() || message.isAllSoundOff())
    {
        silenceAllVoices();
    }
}

void MySynthAudioProcessor::renderSamples (juce::AudioBuffer<float>& buffer, int startSample, int numSamples)
{
    if (numSamples <= 0)
        return;

    const int waveform = juce::jlimit (
        0, 3, (int) std::lround (oscWaveformParam != nullptr ? oscWaveformParam->load() : 0.0f));

    const auto numChannels = buffer.getNumChannels();
    float blockPeak = outputPeak.load (std::memory_order_relaxed) * 0.92f;

    for (int i = 0; i < numSamples; ++i)
    {
        const float tune = tuneSmoothed.getNextValue();
        updatePhaseIncrement (tune);

        const float level = levelSmoothed.getNextValue();
        const float env = ampEnvelope.getNextValue();
        const float amplitude = level * currentVelocity * outputGain * env;

        const float cutoffHz = cutoffSmoothed.getNextValue();
        const float resonance = resonanceSmoothed.getNextValue();
        updateLowpass (cutoffHz, resonance);

        float value = 0.0f;

        if (amplitude > 1.0e-6f && currentNote >= 0)
        {
            value = renderOscillatorSample (phase, phaseIncrement, waveform) * amplitude;
            value *= resonanceMakeup (resonance);
            phase += phaseIncrement;

            while (phase >= twoPi)
                phase -= twoPi;

            while (phase < 0.0)
                phase += twoPi;
        }
        else if (heldNoteCount == 0 && ! ampEnvelope.isSmoothing() && env <= 1.0e-5f)
        {
            currentNote = -1;
            currentVelocity = 0.0f;
            phaseIncrement = 0.0;
        }

        // Keep filtering silence so resonance can ring out instead of clicking off.
        value = lowpassFilter.processSample (0, value);

        blockPeak = juce::jmax (blockPeak, std::abs (value));

        const int sampleIndex = startSample + i;

        for (int channel = 0; channel < numChannels; ++channel)
            buffer.setSample (channel, sampleIndex, value);
    }

    outputPeak.store (blockPeak, std::memory_order_relaxed);
}

void MySynthAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;

    buffer.clear();

    const float levelTarget = oscLevelParam != nullptr ? oscLevelParam->load() : 0.75f;
    const float tuneTarget = oscTuneParam != nullptr ? oscTuneParam->load() : 0.0f;
    const float cutoffTarget = filterCutoffParam != nullptr ? filterCutoffParam->load() : 8000.0f;
    const float resonanceTarget = filterResonanceParam != nullptr ? filterResonanceParam->load() : 0.2f;
    levelSmoothed.setTargetValue (levelTarget);
    tuneSmoothed.setTargetValue (tuneTarget);
    cutoffSmoothed.setTargetValue (juce::jmax (20.0f, cutoffTarget));
    resonanceSmoothed.setTargetValue (resonanceTarget);

    // Bypass leaves the amp at 0 and does not run the ramp. A held note
    // starts the 5 ms attack on this first sounding block.
    if (startAmpRampAfterBypass)
    {
        startAmpRampAfterBypass = false;
        ampEnvelope.setCurrentAndTargetValue (0.0f);

        if (heldNoteCount > 0)
            ampEnvelope.setTargetValue (1.0f);
    }

    const int numSamples = buffer.getNumSamples();
    int samplePos = 0;

    for (const auto metadata : midiMessages)
    {
        const int eventPos = juce::jlimit (0, numSamples, metadata.samplePosition);

        if (eventPos > samplePos)
            renderSamples (buffer, samplePos, eventPos - samplePos);

        handleMidiEvent (metadata.getMessage());
        samplePos = eventPos;
    }

    if (samplePos < numSamples)
        renderSamples (buffer, samplePos, numSamples - samplePos);

    lowpassFilter.snapToZero();

    // Keep rendering through the clickless release tail after the last note-off.
    if (! noteIsOn.load (std::memory_order_relaxed)
        && ! ampEnvelope.isSmoothing()
        && ampEnvelope.getCurrentValue() <= 1.0e-5f)
    {
        ampEnvelope.setCurrentAndTargetValue (0.0f);
    }
}

void MySynthAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    // Bypass still receives MIDI. Ignoring it drops a note-off, and the note
    // is still held when the host un-bypasses.
    buffer.clear();

    for (const auto metadata : midiMessages)
        handleMidiEvent (metadata.getMessage());

    noteIsOn.store (heldNoteCount > 0, std::memory_order_relaxed);

    // Note-ons and note-offs update the stack above. The amp stays at 0, and
    // the 5 ms ramp is not armed or advanced here: a long bypass would
    // otherwise spend the attack in silence. processBlock starts it from 0
    // if a note is still held.
    ampEnvelope.setCurrentAndTargetValue (0.0f);
    startAmpRampAfterBypass = true;

    lowpassFilter.reset();
    outputPeak.store (0.0f, std::memory_order_relaxed);
}

bool MySynthAudioProcessor::hasEditor() const
{
    return true;
}

juce::AudioProcessorEditor* MySynthAudioProcessor::createEditor()
{
    return new MySynthAudioProcessorEditor (*this);
}

void MySynthAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("stateVersion", stateVersion, nullptr);

    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void MySynthAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
    {
        if (xml->hasTagName (apvts.state.getType()))
        {
            auto tree = juce::ValueTree::fromXml (*xml);
            apvts.replaceState (tree);
            apvts.state.setProperty ("stateVersion", stateVersion, nullptr);
        }
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MySynthAudioProcessor();
}
