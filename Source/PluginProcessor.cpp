#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

MySynthAudioProcessor::MySynthAudioProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
}

MySynthAudioProcessor::~MySynthAudioProcessor() = default;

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
    return {};
}

void MySynthAudioProcessor::changeProgramName (int /*index*/, const juce::String& /*newName*/)
{
}

void MySynthAudioProcessor::prepareToPlay (double sampleRate, int /*samplesPerBlock*/)
{
    currentSampleRate = sampleRate > 0.0 ? sampleRate : 44100.0;
    updatePhaseIncrement();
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

void MySynthAudioProcessor::updatePhaseIncrement()
{
    phaseIncrement = (juce::MathConstants<double>::twoPi * currentFrequency) / currentSampleRate;
}

void MySynthAudioProcessor::handleMidi (const juce::MidiBuffer& midiMessages)
{
    for (const auto metadata : midiMessages)
    {
        const auto message = metadata.getMessage();

        if (message.isNoteOn())
        {
            currentNote = message.getNoteNumber();
            currentFrequency = juce::MidiMessage::getMidiNoteInHertz (currentNote);
            updatePhaseIncrement();
            noteIsOn = true;
        }
        else if (message.isNoteOff())
        {
            if (message.getNoteNumber() == currentNote)
            {
                noteIsOn = false;
                currentNote = -1;
            }
        }
        else if (message.isAllNotesOff() || message.isAllSoundOff())
        {
            noteIsOn = false;
            currentNote = -1;
        }
    }
}

void MySynthAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;

    buffer.clear();
    handleMidi (midiMessages);

    if (! noteIsOn)
        return;

    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto value = static_cast<float> (std::sin (phase) * 0.25);
        phase += phaseIncrement;

        if (phase >= juce::MathConstants<double>::twoPi)
            phase -= juce::MathConstants<double>::twoPi;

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

void MySynthAudioProcessor::getStateInformation (juce::MemoryBlock& /*destData*/)
{
}

void MySynthAudioProcessor::setStateInformation (const void* /*data*/, int /*sizeInBytes*/)
{
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MySynthAudioProcessor();
}
