#include "PluginEditor.h"

MySynthAudioProcessorEditor::MySynthAudioProcessorEditor (MySynthAudioProcessor& p)
    : AudioProcessorEditor (&p),
      audioProcessor (p)
{
    juce::ignoreUnused (audioProcessor);
    setSize (400, 200);
}

MySynthAudioProcessorEditor::~MySynthAudioProcessorEditor() = default;

void MySynthAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black);
    g.setColour (juce::Colours::white);
    g.setFont (20.0f);
    g.drawFittedText ("My Synth — Build Test", getLocalBounds(), juce::Justification::centred, 1);
}

void MySynthAudioProcessorEditor::resized()
{
}
