#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <atomic>

class MySynthAudioProcessor : public juce::AudioProcessor
{
public:
    static constexpr const char* paramOscWaveform     = "oscWaveform";
    static constexpr const char* paramOscTune         = "oscTune";
    static constexpr const char* paramOscLevel        = "oscLevel";
    static constexpr const char* paramFilterCutoff    = "filterCutoff";
    static constexpr const char* paramFilterResonance = "filterResonance";
    static constexpr int stateVersion = 2;

    MySynthAudioProcessor();
    ~MySynthAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void reset() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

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
    float getOutputPeak() const noexcept { return outputPeak.load (std::memory_order_relaxed); }

    // One oscillator sample, about ±1. The offline level check calls this directly.
    static float renderOscillatorSample (double phaseRadians,
                                         double phaseIncrementRadians,
                                         int waveformIndex) noexcept;

    juce::AudioProcessorValueTreeState& getAPVTS() noexcept { return apvts; }

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

private:
    struct HeldNote
    {
        int noteNumber = -1;
        float velocity = 0.0f;
    };

    void handleMidiEvent (const juce::MidiMessage& message);
    void pushNote (int noteNumber, float velocity);
    void popNote (int noteNumber);
    void clearHeldNotes();
    void refreshVoiceFromStack (bool resetPhase);
    void silenceAllVoices();
    void updatePhaseIncrement (float tuneSemitones);
    void updateLowpass (float cutoffHz, float resonance);
    float sanitiseCutoff (float cutoffHz) const noexcept;
    void renderSamples (juce::AudioBuffer<float>& buffer, int startSample, int numSamples);

    static float polyBLEP (double t, double dt) noexcept;
    // Integral of polyBLEP across one discontinuity. Zero outside a one-sample neighbourhood.
    static double integratedPolyBLEP (double t, double dt) noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* oscWaveformParam = nullptr;
    std::atomic<float>* oscTuneParam = nullptr;
    std::atomic<float>* oscLevelParam = nullptr;
    std::atomic<float>* filterCutoffParam = nullptr;
    std::atomic<float>* filterResonanceParam = nullptr;

    double currentSampleRate = 44100.0;
    double currentFrequency = 440.0;
    double phase = 0.0;
    double phaseIncrement = 0.0;

    static constexpr int maxHeldNotes = 32;
    HeldNote heldNotes[maxHeldNotes];
    int heldNoteCount = 0;
    int currentNote = -1;
    float currentVelocity = 0.0f;
    std::atomic<bool> noteIsOn { false };
    // Set in bypass. The 5 ms attack is armed on the next processBlock, from 0.
    bool startAmpRampAfterBypass = false;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> ampEnvelope;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> levelSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> tuneSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> cutoffSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> resonanceSmoothed;

    // Mono TPT low-pass. The oscillator is mono, so one channel is enough;
    // the filtered sample is copied to every output channel.
    juce::dsp::StateVariableTPTFilter<float> lowpassFilter;
    float appliedCutoffHz = -1.0f;
    float appliedResonance = -1.0f;

    std::atomic<float> outputPeak { 0.0f };

    static constexpr float clicklessSeconds = 0.005f;
    static constexpr float paramSmoothSeconds = 0.02f;
    static constexpr float filterTailSeconds = 1.0f;
    static constexpr float outputGain = 0.2f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MySynthAudioProcessor)
};
