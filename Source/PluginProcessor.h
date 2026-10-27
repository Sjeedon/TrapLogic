#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>

class MySynthAudioProcessor : public juce::AudioProcessor
{
public:
    static constexpr const char* paramOscWaveform = "oscWaveform";
    static constexpr const char* paramOscTune     = "oscTune";
    static constexpr const char* paramOscLevel    = "oscLevel";

    MySynthAudioProcessor();
    ~MySynthAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    const juce::String getName() const override;

    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int index, const juce::String& newName) override;

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    bool isNoteActive() const noexcept { return noteIsOn.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getAPVTS() noexcept { return apvts; }

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

private:
    void handleMidi (const juce::MidiBuffer& midiMessages);
    void updatePhaseIncrementForCurrentNote();
    static float renderOscillatorSample (double phaseRadians, int waveformIndex) noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* oscWaveformParam = nullptr;
    std::atomic<float>* oscTuneParam = nullptr;
    std::atomic<float>* oscLevelParam = nullptr;

    double currentSampleRate = 44100.0;
    double currentFrequency = 440.0;
    double phase = 0.0;
    double phaseIncrement = 0.0;
    int currentNote = -1;
    std::atomic<bool> noteIsOn { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MySynthAudioProcessor)
};
