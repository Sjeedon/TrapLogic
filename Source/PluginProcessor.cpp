#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    constexpr double twoPi = juce::MathConstants<double>::twoPi;
}

MySynthAudioProcessor::MySynthAudioProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "TrapLogicParams", createParameterLayout())
{
    oscWaveformParam = apvts.getRawParameterValue (paramOscWaveform);
    oscTuneParam     = apvts.getRawParameterValue (paramOscTune);
    oscLevelParam    = apvts.getRawParameterValue (paramOscLevel);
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
    return 0.0;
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

void MySynthAudioProcessor::prepareToPlay (double sampleRate, int /*samplesPerBlock*/)
{
    currentSampleRate = sampleRate > 0.0 ? sampleRate : 44100.0;
    updatePhaseIncrementForCurrentNote();
}

void MySynthAudioProcessor::releaseResources()
{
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

void MySynthAudioProcessor::updatePhaseIncrementForCurrentNote()
{
    if (currentNote < 0 || currentSampleRate <= 0.0)
    {
        phaseIncrement = 0.0;
        return;
    }

    const float tuneSemitones = oscTuneParam != nullptr ? oscTuneParam->load() : 0.0f;
    const double baseHz = juce::MidiMessage::getMidiNoteInHertz (currentNote);
    currentFrequency = baseHz * std::pow (2.0, (double) tuneSemitones / 12.0);
    phaseIncrement = (twoPi * currentFrequency) / currentSampleRate;
}

float MySynthAudioProcessor::renderOscillatorSample (double phaseRadians, int waveformIndex) noexcept
{
    const double t = phaseRadians / twoPi; // 0..1

    switch (waveformIndex)
    {
        case 1: // Saw
            return (float) (2.0 * t - 1.0);

        case 2: // Square
            return phaseRadians < juce::MathConstants<double>::pi ? 1.0f : -1.0f;

        case 3: // Triangle
            return (float) (t < 0.5 ? (4.0 * t - 1.0) : (3.0 - 4.0 * t));

        case 0: // Sine
        default:
            return (float) std::sin (phaseRadians);
    }
}

void MySynthAudioProcessor::handleMidi (const juce::MidiBuffer& midiMessages)
{
    for (const auto metadata : midiMessages)
    {
        const auto message = metadata.getMessage();

        if (message.isNoteOn())
        {
            currentNote = message.getNoteNumber();
            noteIsOn.store (true, std::memory_order_relaxed);
            updatePhaseIncrementForCurrentNote();
        }
        else if (message.isNoteOff())
        {
            if (message.getNoteNumber() == currentNote)
            {
                noteIsOn.store (false, std::memory_order_relaxed);
                currentNote = -1;
                phaseIncrement = 0.0;
            }
        }
        else if (message.isAllNotesOff() || message.isAllSoundOff())
        {
            noteIsOn.store (false, std::memory_order_relaxed);
            currentNote = -1;
            phaseIncrement = 0.0;
        }
    }
}

void MySynthAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;

    buffer.clear();
    handleMidi (midiMessages);

    if (! noteIsOn.load (std::memory_order_relaxed) || currentNote < 0)
        return;

    // Keep pitch current if tune is automated while a note is held.
    updatePhaseIncrementForCurrentNote();

    const int waveform = juce::jlimit (0, 3, (int) std::lround (oscWaveformParam != nullptr ? oscWaveformParam->load() : 0.0f));
    const float level = oscLevelParam != nullptr ? oscLevelParam->load() : 0.75f;
    const float amplitude = level * 0.2f;

    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto value = renderOscillatorSample (phase, waveform) * amplitude;
        phase += phaseIncrement;

        if (phase >= twoPi)
            phase -= twoPi;

        for (int channel = 0; channel < numChannels; ++channel)
            buffer.setSample (channel, sample, value);
    }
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
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, destData);
}

void MySynthAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MySynthAudioProcessor();
}
