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
    envAttackParam       = apvts.getRawParameterValue (paramEnvAttack);
    envDecayParam        = apvts.getRawParameterValue (paramEnvDecay);
    envSustainParam      = apvts.getRawParameterValue (paramEnvSustain);
    envReleaseParam      = apvts.getRawParameterValue (paramEnvRelease);
    lfoRateParam         = apvts.getRawParameterValue (paramLfoRate);
    lfoAmountParam       = apvts.getRawParameterValue (paramLfoAmount);
    lfoTargetParam       = apvts.getRawParameterValue (paramLfoTarget);

    apvts.state.setProperty ("stateVersion", stateVersion, nullptr);
}

namespace
{
    // Equal seconds per octave. The knob and the host share this curve.
    juce::NormalisableRange<float> logarithmicSeconds (float start, float end)
    {
        return {
            start, end,
            [] (float rangeStart, float rangeEnd, float normalised)
            {
                return rangeStart * std::pow (rangeEnd / rangeStart, normalised);
            },
            [] (float rangeStart, float rangeEnd, float value)
            {
                if (value <= rangeStart || rangeEnd <= rangeStart)
                    return 0.0f;

                return std::log (value / rangeStart) / std::log (rangeEnd / rangeStart);
            },
            [] (float rangeStart, float rangeEnd, float value)
            {
                return juce::jlimit (rangeStart, rangeEnd, value);
            }
        };
    }

    bool envelopeValueDiffers (float a, float b) noexcept
    {
        return std::abs (a - b) > 1.0e-7f;
    }
}

void MySynthAudioProcessor::AmplitudeEnvelope::setSampleRate (double newSampleRate) noexcept
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 44100.0;

    const float keptAttack = attack;
    const float keptDecay = decay;
    const float keptSustain = sustain;
    const float keptRelease = release;
    attack = -1.0f;
    setParameters (keptAttack, keptDecay, keptSustain, keptRelease);

    if (stage == Stage::release && release > 0.0f && level > 1.0e-8f && sampleRate > 0.0)
        releaseRate = level / (release * (float) sampleRate);
}

void MySynthAudioProcessor::AmplitudeEnvelope::setParameters (float attackSeconds,
                                                             float decaySeconds,
                                                             float sustainLevel,
                                                             float releaseSeconds) noexcept
{
    const float nextAttack = juce::jmax (0.0f, attackSeconds);
    const float nextDecay = juce::jmax (0.0f, decaySeconds);
    const float nextSustain = juce::jlimit (0.0f, 1.0f, sustainLevel);
    const float nextRelease = juce::jmax (0.0f, releaseSeconds);
    const bool releaseChanged = envelopeValueDiffers (nextRelease, release);

    if (! envelopeValueDiffers (nextAttack, attack)
        && ! envelopeValueDiffers (nextDecay, decay)
        && ! envelopeValueDiffers (nextSustain, sustain)
        && ! releaseChanged)
        return;

    attack = nextAttack;
    decay = nextDecay;
    sustain = nextSustain;
    release = nextRelease;

    const auto rateFor = [this] (float distance, float seconds)
    {
        return (seconds > 0.0f && sampleRate > 0.0)
                   ? distance / (seconds * (float) sampleRate)
                   : 0.0f;
    };

    attackRate = rateFor (1.0f, attack);
    decayRate = rateFor (1.0f - sustain, decay);

    if (stage == Stage::release)
    {
        // Retune from the current level only when Release actually moved.
        // Recomputing every block would turn the tail into an exponential.
        if (releaseChanged)
        {
            if (release > 0.0f && level > 1.0e-8f && sampleRate > 0.0)
                releaseRate = level / (release * (float) sampleRate);
            else
                reset();
        }

        return;
    }

    if (stage == Stage::decay && (decayRate <= 0.0f || level <= sustain))
    {
        level = sustain;
        stage = Stage::sustain;
    }
    else if (stage == Stage::attack && attackRate <= 0.0f)
    {
        level = 1.0f;
        stage = decayRate > 0.0f ? Stage::decay : Stage::sustain;

        if (stage == Stage::sustain)
            level = sustain;
    }
    else if (stage == Stage::sustain)
    {
        level = sustain;
    }
}

void MySynthAudioProcessor::AmplitudeEnvelope::setReleaseTime (float releaseSeconds) noexcept
{
    const float next = juce::jmax (0.0f, releaseSeconds);

    if (! envelopeValueDiffers (next, release))
        return;

    release = next;

    if (stage != Stage::release)
        return;

    if (release > 0.0f && level > 1.0e-8f && sampleRate > 0.0)
        releaseRate = level / (release * (float) sampleRate);
    else
        reset();
}

void MySynthAudioProcessor::AmplitudeEnvelope::reset() noexcept
{
    level = 0.0f;
    releaseRate = 0.0f;
    stage = Stage::idle;
}

void MySynthAudioProcessor::AmplitudeEnvelope::noteOn() noexcept
{
    if (attackRate > 0.0f)
    {
        stage = Stage::attack;
        return;
    }

    if (decayRate > 0.0f)
    {
        level = 1.0f;
        stage = Stage::decay;
        return;
    }

    level = sustain;
    stage = Stage::sustain;
}

void MySynthAudioProcessor::AmplitudeEnvelope::noteOff() noexcept
{
    if (stage == Stage::idle || stage == Stage::release)
        return;

    if (release > 0.0f && level > 1.0e-8f && sampleRate > 0.0)
    {
        releaseRate = level / (release * (float) sampleRate);
        stage = Stage::release;
        return;
    }

    reset();
}

float MySynthAudioProcessor::AmplitudeEnvelope::getNextSample() noexcept
{
    switch (stage)
    {
        case Stage::idle:
            return 0.0f;

        case Stage::attack:
            level += attackRate;

            if (level >= 1.0f)
            {
                level = 1.0f;
                stage = decayRate > 0.0f ? Stage::decay : Stage::sustain;

                if (stage == Stage::sustain)
                    level = sustain;
            }

            break;

        case Stage::decay:
            level -= decayRate;

            if (decayRate <= 0.0f || level <= sustain)
            {
                level = sustain;
                stage = Stage::sustain;
            }

            break;

        case Stage::sustain:
            level = sustain;
            break;

        case Stage::release:
            level -= releaseRate;

            if (level <= 0.0f)
                reset();

            break;
    }

    return level;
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

    const auto timeRange = logarithmicSeconds (envTimeMinSeconds, envTimeMaxSeconds);
    // The unit switches between ms and s, so it lives in the value text.
    // A fixed "s" label would be drawn again by the host ("5 ms s").
    const auto timeAttributes = juce::AudioParameterFloatAttributes()
        .withStringFromValueFunction ([] (float value, int maximumStringLength)
        {
            const auto text = NeoKnob::formatEnvelopeSeconds ((double) value);
            return maximumStringLength > 0 ? text.substring (0, maximumStringLength) : text;
        })
        .withValueFromStringFunction ([] (const juce::String& text)
        {
            return NeoKnob::parseEnvelopeSeconds (text);
        });

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { paramEnvAttack, 1 },
        "Env Attack",
        timeRange,
        envAttackDefaultSeconds,
        timeAttributes));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { paramEnvDecay, 1 },
        "Env Decay",
        timeRange,
        envDecayDefaultSeconds,
        timeAttributes));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { paramEnvSustain, 1 },
        "Env Sustain",
        juce::NormalisableRange<float> (0.0f, 1.0f),
        envSustainDefault));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { paramEnvRelease, 1 },
        "Env Release",
        timeRange,
        envReleaseDefaultSeconds,
        timeAttributes));

    // One decimal matches the Rate knob (its span is wider than 5).
    // The unit is the label, so the host does not draw "Hz Hz".
    const auto rateAttributes = juce::AudioParameterFloatAttributes()
        .withLabel ("Hz")
        .withStringFromValueFunction ([] (float value, int maximumStringLength)
        {
            auto text = juce::String (value, 1);
            return maximumStringLength > 0 ? text.substring (0, maximumStringLength) : text;
        });

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { paramLfoRate, 1 },
        "LFO Rate",
        juce::NormalisableRange<float> (lfoRateMinHz, lfoRateMaxHz),
        lfoRateDefaultHz,
        rateAttributes));

    // Two decimals match the Amount knob (its span is under 5).
    const auto amountAttributes = juce::AudioParameterFloatAttributes()
        .withStringFromValueFunction ([] (float value, int maximumStringLength)
        {
            auto text = juce::String (value, 2);
            return maximumStringLength > 0 ? text.substring (0, maximumStringLength) : text;
        });

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { paramLfoAmount, 1 },
        "LFO Amount",
        juce::NormalisableRange<float> (0.0f, 1.0f),
        lfoAmountDefault,
        amountAttributes));

    params.push_back (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { paramLfoTarget, 1 },
        "LFO Target",
        juce::StringArray { "Cutoff", "Pitch", "Volume" },
        lfoTargetCutoff));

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
    // Release can run for the full knob (5 s). The low-pass may still ring
    // after the envelope has reached 0, so the host tail includes both.
    return (double) envTimeMaxSeconds + (double) filterTailSeconds;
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

    startEnvelopeAfterBypass = false;
    clearOutputPeak = false;
    levelSmoothed.reset (currentSampleRate, (double) paramSmoothSeconds);
    tuneSmoothed.reset (currentSampleRate, (double) paramSmoothSeconds);
    sustainSmoothed.reset (currentSampleRate, (double) paramSmoothSeconds);
    cutoffSmoothed.reset (currentSampleRate, (double) paramSmoothSeconds);
    resonanceSmoothed.reset (currentSampleRate, (double) paramSmoothSeconds);
    lfoRateSmoothed.reset (currentSampleRate, (double) paramSmoothSeconds);
    lfoAmountSmoothed.reset (currentSampleRate, (double) paramSmoothSeconds);
    lfoCutoffMix.reset (currentSampleRate, (double) paramSmoothSeconds);
    lfoPitchMix.reset (currentSampleRate, (double) paramSmoothSeconds);
    lfoVolumeMix.reset (currentSampleRate, (double) paramSmoothSeconds);

    const float level = oscLevelParam != nullptr ? oscLevelParam->load() : 0.75f;
    const float tune = oscTuneParam != nullptr ? oscTuneParam->load() : 0.0f;
    const float cutoff = filterCutoffParam != nullptr ? filterCutoffParam->load() : 8000.0f;
    const float resonance = filterResonanceParam != nullptr ? filterResonanceParam->load() : 0.2f;
    const float sustain = envSustainParam != nullptr ? envSustainParam->load() : envSustainDefault;
    const float lfoRate = lfoRateParam != nullptr ? lfoRateParam->load() : lfoRateDefaultHz;
    const float lfoAmount = lfoAmountParam != nullptr ? lfoAmountParam->load() : lfoAmountDefault;

    levelSmoothed.setCurrentAndTargetValue (level);
    tuneSmoothed.setCurrentAndTargetValue (tune);
    sustainSmoothed.setCurrentAndTargetValue (sustain);
    cutoffSmoothed.setCurrentAndTargetValue (juce::jmax (20.0f, cutoff));
    resonanceSmoothed.setCurrentAndTargetValue (resonance);
    lfoRateSmoothed.setCurrentAndTargetValue (juce::jlimit (lfoRateMinHz, lfoRateMaxHz, lfoRate));
    lfoAmountSmoothed.setCurrentAndTargetValue (juce::jlimit (0.0f, 1.0f, lfoAmount));
    updateLfoTargetMix (true);

    amplitudeEnvelope.setSampleRate (currentSampleRate);
    amplitudeEnvelope.reset();
    envelopeLevel = 0.0f;
    applyEnvelopeParameters();

    if (noteIsOn.load() && heldNoteCount > 0)
        amplitudeEnvelope.noteOn();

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
    amplitudeEnvelope.reset();
    envelopeLevel = 0.0f;
    startEnvelopeAfterBypass = false;
    clearOutputPeak = false;
    lfoPhase = 0.0;
    currentLfo = 0.0f;
    currentTremoloGain = 1.0f;
    lfoModulation.store (0.0f, std::memory_order_relaxed);
    tremoloGain.store (1.0f, std::memory_order_relaxed);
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

float MySynthAudioProcessor::renderLfoSample (double phase01) noexcept
{
    // Same triangle as OledDisplay::paintLfo: +1 at the start of the cycle,
    // -1 halfway through. Amount scales this to ±depth.
    double t = phase01 - std::floor (phase01);

    if (t < 0.0 || t >= 1.0)
        t = 0.0;

    return (float) (2.0 * std::abs (2.0 * t - 1.0) - 1.0);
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
    // Snap the amp. A release tail would re-excite a high-Q filter after the reset.
    amplitudeEnvelope.reset();
    envelopeLevel = 0.0f;
    lowpassFilter.reset();
    outputPeak.store (0.0f, std::memory_order_relaxed);
    clearOutputPeak = true;
}

void MySynthAudioProcessor::releaseAllNotes()
{
    clearHeldNotes();
    // Pitch and velocity stay so the release tail keeps sounding.
    // The filter is left running; All Sound Off is the instant cut.
    noteIsOn.store (false, std::memory_order_relaxed);
    applyEnvelopeParameters();
    amplitudeEnvelope.noteOff();
}

void MySynthAudioProcessor::updateSustainTarget()
{
    const float target = envSustainParam != nullptr ? envSustainParam->load() : envSustainDefault;

    if (! amplitudeEnvelope.isActive())
        sustainSmoothed.setCurrentAndTargetValue (target);
    else
        sustainSmoothed.setTargetValue (target);
}

void MySynthAudioProcessor::applyEnvelopeParameters()
{
    const float attack = envAttackParam != nullptr ? envAttackParam->load() : envAttackDefaultSeconds;
    const float decay = envDecayParam != nullptr ? envDecayParam->load() : envDecayDefaultSeconds;
    const float release = envReleaseParam != nullptr ? envReleaseParam->load() : envReleaseDefaultSeconds;

    if (amplitudeEnvelope.isReleasing())
    {
        amplitudeEnvelope.setReleaseTime (release);
        return;
    }

    amplitudeEnvelope.setParameters (attack, decay, sustainSmoothed.getCurrentValue(), release);
}

void MySynthAudioProcessor::applyLegacyEnvelopeDefaults()
{
    const char* ids[] = { paramEnvAttack, paramEnvDecay, paramEnvSustain, paramEnvRelease };

    for (const char* paramId : ids)
        if (auto* parameter = apvts.getParameter (paramId))
            parameter->setValueNotifyingHost (parameter->getDefaultValue());
}

void MySynthAudioProcessor::applyLegacyLfoDefaults()
{
    const char* ids[] = { paramLfoRate, paramLfoAmount };

    for (const char* paramId : ids)
        if (auto* parameter = apvts.getParameter (paramId))
            parameter->setValueNotifyingHost (parameter->getDefaultValue());
}

void MySynthAudioProcessor::applyLegacyLfoTargetDefault()
{
    if (auto* parameter = apvts.getParameter (paramLfoTarget))
        parameter->setValueNotifyingHost (parameter->getDefaultValue());
}

void MySynthAudioProcessor::updateLfoTargetMix (bool snap) noexcept
{
    const int target = juce::jlimit (
        0, 2, (int) std::lround (lfoTargetParam != nullptr ? lfoTargetParam->load() : 0.0f));

    const float cutoff = target == lfoTargetCutoff ? 1.0f : 0.0f;
    const float pitch = target == lfoTargetPitch ? 1.0f : 0.0f;
    const float volume = target == lfoTargetVolume ? 1.0f : 0.0f;

    if (snap)
    {
        lfoCutoffMix.setCurrentAndTargetValue (cutoff);
        lfoPitchMix.setCurrentAndTargetValue (pitch);
        lfoVolumeMix.setCurrentAndTargetValue (volume);
        return;
    }

    lfoCutoffMix.setTargetValue (cutoff);
    lfoPitchMix.setTargetValue (pitch);
    lfoVolumeMix.setTargetValue (volume);
}

void MySynthAudioProcessor::refreshVoiceFromStack (bool triggerAttack)
{
    if (heldNoteCount <= 0)
    {
        // Keep pitch and velocity through the release tail.
        noteIsOn.store (false, std::memory_order_relaxed);
        applyEnvelopeParameters();
        amplitudeEnvelope.noteOff();
        return;
    }

    const auto& top = heldNotes[heldNoteCount - 1];
    const bool ampOpen = envelopeLevel > ampOpenThreshold;

    currentNote = top.noteNumber;
    currentVelocity = top.velocity;
    noteIsOn.store (true, std::memory_order_relaxed);

    // A fresh note starts at phase 0. Retrigger and legato keep the phase so
    // the oscillator does not jump while the amp is open. The filter is not reset.
    if (triggerAttack && ! ampOpen)
        phase = 0.0;

    if (triggerAttack)
    {
        // Leave release before pushing parameters. noteOn keeps the current
        // level, then the rates update for the attack that just started.
        amplitudeEnvelope.noteOn();
        applyEnvelopeParameters();
    }

    updatePhaseIncrement (tuneSmoothed.getCurrentValue());
}

void MySynthAudioProcessor::handleMidiEvent (const juce::MidiMessage& message)
{
    if (message.isNoteOn())
    {
        const float velocity = juce::jlimit (0.0f, 1.0f, message.getFloatVelocity());
        pushNote (message.getNoteNumber(), velocity > 0.0f ? velocity : 1.0f);
        refreshVoiceFromStack (true);
    }
    else if (message.isNoteOff())
    {
        popNote (message.getNoteNumber());
        refreshVoiceFromStack (false);
    }
    else if (message.isAllSoundOff())
    {
        silenceAllVoices();
    }
    else if (message.isAllNotesOff())
    {
        releaseAllNotes();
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
        const float level = levelSmoothed.getNextValue();
        const float sustain = sustainSmoothed.getNextValue();

        // Free-running triangle. Rate, amount, and the destination mix track
        // the parameters, including host automation. Amount 0 makes currentLfo
        // an exact 0, so cutoff, pitch, and volume stay on the unmodulated path.
        const float lfoRateHz = lfoRateSmoothed.getNextValue();
        const float lfoDepth = lfoAmountSmoothed.getNextValue();
        const float wCutoff = lfoCutoffMix.getNextValue();
        const float wPitch = lfoPitchMix.getNextValue();
        const float wVolume = lfoVolumeMix.getNextValue();
        currentLfo = lfoDepth * renderLfoSample (lfoPhase);

        if (currentSampleRate > 0.0)
            lfoPhase += (double) lfoRateHz / currentSampleRate;

        if (lfoPhase >= 1.0)
            lfoPhase -= std::floor (lfoPhase);

        const float pitchOffset = currentLfo * lfoPitchSemitones * wPitch;
        updatePhaseIncrement (tune + pitchOffset);

        const float attack = envAttackParam != nullptr ? envAttackParam->load() : envAttackDefaultSeconds;
        const float decay = envDecayParam != nullptr ? envDecayParam->load() : envDecayDefaultSeconds;
        const float release = envReleaseParam != nullptr ? envReleaseParam->load() : envReleaseDefaultSeconds;

        // Skip full updates while releasing so a sustain of 0 cannot cut the tail.
        // Release time still tracks the knob, from the current level.
        if (amplitudeEnvelope.isReleasing())
            amplitudeEnvelope.setReleaseTime (release);
        else
            amplitudeEnvelope.setParameters (attack, decay, sustain, release);

        const float env = amplitudeEnvelope.getNextSample();
        envelopeLevel = env;
        const float amplitude = level * currentVelocity * outputGain * env;

        float cutoffHz = cutoffSmoothed.getNextValue();
        const float octaves = currentLfo * lfoCutoffOctaves * wCutoff;

        // Skip the multiply at zero depth so the cutoff word is unchanged.
        if (std::abs (octaves) > 0.0f)
            cutoffHz *= std::exp2 (octaves);

        const float resonance = resonanceSmoothed.getNextValue();
        updateLowpass (cutoffHz, resonance);

        float value = 0.0f;

        if (currentNote >= 0)
        {
            // Keep advancing phase through a quiet attack so a retrigger cannot jump.
            value = renderOscillatorSample (phase, phaseIncrement, waveform) * amplitude;
            value *= resonanceMakeup (resonance);
            phase += phaseIncrement;

            while (phase >= twoPi)
                phase -= twoPi;

            while (phase < 0.0)
                phase += twoPi;
        }

        if (heldNoteCount == 0 && ! amplitudeEnvelope.isActive())
        {
            currentNote = -1;
            currentVelocity = 0.0f;
            phaseIncrement = 0.0;
        }

        // Keep filtering silence so resonance can ring out instead of clicking off.
        value = lowpassFilter.processSample (0, value);

        // gain = 1 - amount * (1 - lfo) / 2, with the 20 ms volume mix.
        // currentLfo is amount * lfo, so the duck is amount * (1 - lfo) / 2.
        // Amount 0 and a closed mix are exactly 1. The gain never exceeds 1.
        // Skipping the multiply at unity keeps amount 0 bit-identical.
        const float duck = wVolume * (lfoDepth - currentLfo) * 0.5f;
        currentTremoloGain = 1.0f;

        if (std::abs (duck) > 0.0f)
        {
            currentTremoloGain = 1.0f - duck;
            value *= currentTremoloGain;
        }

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
    const float lfoRateTarget = lfoRateParam != nullptr ? lfoRateParam->load() : lfoRateDefaultHz;
    const float lfoAmountTarget = lfoAmountParam != nullptr ? lfoAmountParam->load() : lfoAmountDefault;
    levelSmoothed.setTargetValue (levelTarget);
    tuneSmoothed.setTargetValue (tuneTarget);
    cutoffSmoothed.setTargetValue (juce::jmax (20.0f, cutoffTarget));
    resonanceSmoothed.setTargetValue (resonanceTarget);
    lfoRateSmoothed.setTargetValue (juce::jlimit (lfoRateMinHz, lfoRateMaxHz, lfoRateTarget));
    lfoAmountSmoothed.setTargetValue (juce::jlimit (0.0f, 1.0f, lfoAmountTarget));
    updateLfoTargetMix (false);

    // Bypass holds the envelope at 0 and does not advance it. A held note
    // starts its attack from 0 on this first sounding block.
    const bool resumeAfterBypass = startEnvelopeAfterBypass;

    if (resumeAfterBypass)
    {
        startEnvelopeAfterBypass = false;
        amplitudeEnvelope.reset();
        envelopeLevel = 0.0f;
    }

    updateSustainTarget();
    applyEnvelopeParameters();

    if (resumeAfterBypass && heldNoteCount > 0)
    {
        noteIsOn.store (true, std::memory_order_relaxed);
        amplitudeEnvelope.noteOn();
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

    if (! noteIsOn.load (std::memory_order_relaxed) && ! amplitudeEnvelope.isActive())
    {
        amplitudeEnvelope.reset();
        envelopeLevel = 0.0f;
    }

    if (clearOutputPeak)
    {
        outputPeak.store (0.0f, std::memory_order_relaxed);
        clearOutputPeak = false;
    }

    lfoModulation.store (currentLfo, std::memory_order_relaxed);
    tremoloGain.store (currentTremoloGain, std::memory_order_relaxed);
}

void MySynthAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    // Bypass still receives MIDI. Ignoring it drops a note-off, and the note
    // is still held when the host un-bypasses.
    buffer.clear();

    // The amp is closed for the whole bypass, so a note-on may restart phase.
    // That restart is silent. The stack itself still follows every event.
    envelopeLevel = 0.0f;
    amplitudeEnvelope.reset();

    for (const auto metadata : midiMessages)
        handleMidiEvent (metadata.getMessage());

    noteIsOn.store (heldNoteCount > 0, std::memory_order_relaxed);

    // Do not advance or arm the attack here. A long bypass would otherwise
    // spend it in silence. processBlock starts it from 0 if a note is held.
    amplitudeEnvelope.reset();
    envelopeLevel = 0.0f;
    startEnvelopeAfterBypass = true;
    clearOutputPeak = false;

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
            const int loadedVersion = (int) tree.getProperty ("stateVersion", 1);

            apvts.replaceState (tree);

            // Missing A/D/S/R keys keep whatever the live parameters currently
            // hold. Versions 1 and 2 never saved an envelope, so put the defaults back.
            if (loadedVersion < 3)
                applyLegacyEnvelopeDefaults();

            if (loadedVersion < 4)
                applyLegacyLfoDefaults();

            if (loadedVersion < 5)
                applyLegacyLfoTargetDefault();

            apvts.state.setProperty ("stateVersion", stateVersion, nullptr);
        }
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MySynthAudioProcessor();
}
