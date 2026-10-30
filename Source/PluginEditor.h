#pragma once

#include "PluginProcessor.h"
#include "UI/TrapLogicControls.h"

class MySynthAudioProcessorEditor : public juce::AudioProcessorEditor,
                                    private juce::Timer
{
public:
    explicit MySynthAudioProcessorEditor (MySynthAudioProcessor&);
    ~MySynthAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void paintHeader (juce::Graphics& g, juce::Rectangle<int> area) const;
    void paintSectionIndex (juce::Graphics& g, juce::Rectangle<int> area) const;
    void updateOscDisplay (int waveformIndex);
    void updateFilterDisplay();
    void updateEnvelopeDisplay();
    void setupOscillatorAttachments();
    void setupFilterAttachments();
    void setupEnvelopeAttachments();
    void setupLfoAttachments();
    void updateLfoDisplay();
    void attachKnob (juce::RangedAudioParameter& parameter,
                     NeoKnob& knob,
                     std::unique_ptr<juce::ParameterAttachment>& attachment);

    MySynthAudioProcessor& audioProcessor;

    NeoPanel oscPanel    { "OSCILLATOR", TrapLogicColours::sectionOsc() };
    NeoPanel filterPanel { "FILTER",     TrapLogicColours::sectionFilter() };
    NeoPanel envPanel    { "ENVELOPE",   TrapLogicColours::sectionEnv() };
    NeoPanel modPanel    { "LFO",        TrapLogicColours::sectionMod() };
    NeoPanel fxPanel     { "EFFECTS",    TrapLogicColours::sectionFx() };
    NeoPanel outPanel    { "MASTER",     TrapLogicColours::sectionOut() };

    OledDisplay oscDisplay    { OledDisplay::Mode::Waveform, TrapLogicColours::accent() };
    OledDisplay filterDisplay { OledDisplay::Mode::Filter,   TrapLogicColours::accent() };
    OledDisplay envDisplay    { OledDisplay::Mode::Envelope, TrapLogicColours::accent() };
    OledDisplay modDisplay    { OledDisplay::Mode::Lfo,      TrapLogicColours::accent() };
    OledDisplay fxDisplay     { OledDisplay::Mode::Effects,  TrapLogicColours::accent() };
    OledDisplay outDisplay    { OledDisplay::Mode::Output,   TrapLogicColours::accent() };

    NeoSelector waveSelector { { "SIN", "SAW", "SQR", "TRI" }, TrapLogicColours::accent(), 0 };
    NeoKnob oscTune  { "Tune",  TrapLogicColours::accent(), -12.0, 12.0, 0.0, " st" };
    NeoKnob oscLevel { "Level", TrapLogicColours::accent(), 0.0, 1.0, 0.75 };

    NeoSelector filterType { { "LP", "BP", "HP" }, TrapLogicColours::accent(), 0 };
    NeoKnob cutoff    { "Cutoff", TrapLogicColours::accent(), 20.0, 20000.0, 8000.0, " Hz",
                        NeoKnob::SizeHint::Primary, NeoKnob::Mapping::Logarithmic };
    NeoKnob resonance { "Res",    TrapLogicColours::accent(), 0.0, 1.0, 0.2 };

    NeoKnob attack  { "A", TrapLogicColours::accent(),
                      (double) MySynthAudioProcessor::envTimeMinSeconds,
                      (double) MySynthAudioProcessor::envTimeMaxSeconds,
                      (double) MySynthAudioProcessor::envAttackDefaultSeconds, {},
                      NeoKnob::SizeHint::Secondary, NeoKnob::Mapping::Logarithmic,
                      NeoKnob::Readout::EnvelopeSeconds };
    NeoKnob decay   { "D", TrapLogicColours::accent(),
                      (double) MySynthAudioProcessor::envTimeMinSeconds,
                      (double) MySynthAudioProcessor::envTimeMaxSeconds,
                      (double) MySynthAudioProcessor::envDecayDefaultSeconds, {},
                      NeoKnob::SizeHint::Secondary, NeoKnob::Mapping::Logarithmic,
                      NeoKnob::Readout::EnvelopeSeconds };
    NeoKnob sustain { "S", TrapLogicColours::accent(), 0.0, 1.0,
                      (double) MySynthAudioProcessor::envSustainDefault };
    NeoKnob release { "R", TrapLogicColours::accent(),
                      (double) MySynthAudioProcessor::envTimeMinSeconds,
                      (double) MySynthAudioProcessor::envTimeMaxSeconds,
                      (double) MySynthAudioProcessor::envReleaseDefaultSeconds, {},
                      NeoKnob::SizeHint::Secondary, NeoKnob::Mapping::Logarithmic,
                      NeoKnob::Readout::EnvelopeSeconds };

    NeoSelector lfoTarget { { "Cutoff", "Pitch", "Volume" }, TrapLogicColours::accent(), 0 };
    NeoKnob lfoRate   { "Rate",   TrapLogicColours::accent(), 0.1, 20.0, 2.5, " Hz" };
    NeoKnob lfoAmount { "Amount", TrapLogicColours::accent(), 0.0, 1.0, 0.35 };

    NeoKnob reverb { "Reverb", TrapLogicColours::accent(), 0.0, 1.0, 0.2 };
    NeoKnob delay  { "Delay",  TrapLogicColours::accent(), 0.0, 1.0, 0.15 };

    NeoKnob master { "Master", TrapLogicColours::accent(), 0.0, 1.0, 0.8, {},
                     NeoKnob::SizeHint::Primary };
    OutputMeter outputMeter;

    std::unique_ptr<juce::ParameterAttachment> waveAttachment;
    std::unique_ptr<juce::ParameterAttachment> tuneAttachment;
    std::unique_ptr<juce::ParameterAttachment> levelAttachment;
    std::unique_ptr<juce::ParameterAttachment> cutoffAttachment;
    std::unique_ptr<juce::ParameterAttachment> resonanceAttachment;
    std::unique_ptr<juce::ParameterAttachment> attackAttachment;
    std::unique_ptr<juce::ParameterAttachment> decayAttachment;
    std::unique_ptr<juce::ParameterAttachment> sustainAttachment;
    std::unique_ptr<juce::ParameterAttachment> releaseAttachment;
    std::unique_ptr<juce::ParameterAttachment> lfoTargetAttachment;
    std::unique_ptr<juce::ParameterAttachment> lfoRateAttachment;
    std::unique_ptr<juce::ParameterAttachment> lfoAmountAttachment;

    float displayedMeterLevel = 0.0f;
    // -1 until the timer has copied the host sample rate onto the filter trace.
    double displayedFilterSampleRate = -1.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MySynthAudioProcessorEditor)
};
