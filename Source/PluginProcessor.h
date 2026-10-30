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
    static constexpr const char* paramEnvAttack       = "envAttack";
    static constexpr const char* paramEnvDecay        = "envDecay";
    static constexpr const char* paramEnvSustain      = "envSustain";
    static constexpr const char* paramEnvRelease      = "envRelease";
    static constexpr const char* paramLfoRate         = "lfoRate";
    static constexpr const char* paramLfoAmount       = "lfoAmount";
    static constexpr const char* paramLfoTarget       = "lfoTarget";

    // stateVersion 1: oscillator. 2: low-pass. 3: amplitude envelope.
    // 4: LFO rate and amount. 5: LFO destination.
    // Versions 1 and 2 have no A/D/S/R keys; loading them restores the envelope defaults.
    // Versions before 4 have no LFO rate/amount keys; loading them restores those defaults.
    // Versions before 5 have no destination; loading them selects Cutoff.
    static constexpr int stateVersion = 5;

    // Logarithmic time range. Normalised 0.5 is the geometric centre, sqrt(min*max) ≈ 70.7 ms.
    static constexpr float envTimeMinSeconds = 0.001f;
    static constexpr float envTimeMaxSeconds = 5.0f;
    static constexpr float envAttackDefaultSeconds  = 0.005f;
    static constexpr float envDecayDefaultSeconds   = 0.250f;
    static constexpr float envSustainDefault        = 0.700f;
    static constexpr float envReleaseDefaultSeconds = 0.350f;

    // Linear, matching the LFO knobs. Rate is free-running Hz, not tempo synced.
    static constexpr float lfoRateMinHz = 0.1f;
    static constexpr float lfoRateMaxHz = 20.0f;
    static constexpr float lfoRateDefaultHz = 2.5f;
    static constexpr float lfoAmountDefault = 0.35f;

    // AudioParameterChoice indexes. Cutoff is the default for old presets.
    static constexpr int lfoTargetCutoff = 0;
    static constexpr int lfoTargetPitch = 1;
    static constexpr int lfoTargetVolume = 2;
    // Amount 1 and a triangle peak of ±1 reach these depths.
    // Cutoff moves in octaves around the cutoff knob. Pitch is vibrato.
    // Volume gain is 1 - amount * (1 - lfo) / 2. Amount 1 swings from 0 to 1
    // and never exceeds the dry signal.
    static constexpr float lfoCutoffOctaves = 4.0f;
    static constexpr float lfoPitchSemitones = 2.0f;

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

    // Bipolar triangle, about ±1, matching the LFO display. phase01 wraps.
    static float renderLfoSample (double phase01) noexcept;

    // Last LFO sample from the most recent processBlock, scaled by amount (±amount).
    float getLfoModulation() const noexcept { return lfoModulation.load (std::memory_order_relaxed); }

    // Cutoff actually handed to the low-pass, after octave modulation and the clamp.
    float getRenderedCutoffHz() const noexcept { return appliedCutoffHz; }

    // Output tremolo gain from the most recent processBlock. Always >= 0.
    float getTremoloGain() const noexcept { return tremoloGain.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getAPVTS() noexcept { return apvts; }

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

private:
    // Linear ADSR with the same stages as juce::ADSR. Parameter updates stay
    // click-free while a note is sounding: juce::ADSR::setParameters rewrites the
    // release slope and, when sustain is 0, snaps an in-progress release to silence.
    struct AmplitudeEnvelope
    {
        enum class Stage { idle, attack, decay, sustain, release };

        void setSampleRate (double newSampleRate) noexcept;
        void setParameters (float attackSeconds,
                            float decaySeconds,
                            float sustainLevel,
                            float releaseSeconds) noexcept;
        void setReleaseTime (float releaseSeconds) noexcept;
        void reset() noexcept;
        void noteOn() noexcept;
        void noteOff() noexcept;
        float getNextSample() noexcept;

        float getCurrentValue() const noexcept { return level; }
        bool isActive() const noexcept { return stage != Stage::idle; }
        bool isReleasing() const noexcept { return stage == Stage::release; }

        Stage stage = Stage::idle;
        double sampleRate = 44100.0;
        float attack = 0.0f;
        float decay = 0.0f;
        float sustain = 1.0f;
        float release = 0.0f;
        float level = 0.0f;
        float attackRate = 0.0f;
        float decayRate = 0.0f;
        float releaseRate = 0.0f;
    };

    struct HeldNote
    {
        int noteNumber = -1;
        float velocity = 0.0f;
    };

    void handleMidiEvent (const juce::MidiMessage& message);
    void pushNote (int noteNumber, float velocity);
    void popNote (int noteNumber);
    void clearHeldNotes();
    void refreshVoiceFromStack (bool triggerAttack);
    void silenceAllVoices();
    void releaseAllNotes();
    void updateSustainTarget();
    void applyEnvelopeParameters();
    void applyLegacyEnvelopeDefaults();
    void applyLegacyLfoDefaults();
    void applyLegacyLfoTargetDefault();
    void updateLfoTargetMix (bool snap) noexcept;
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
    std::atomic<float>* envAttackParam = nullptr;
    std::atomic<float>* envDecayParam = nullptr;
    std::atomic<float>* envSustainParam = nullptr;
    std::atomic<float>* envReleaseParam = nullptr;
    std::atomic<float>* lfoRateParam = nullptr;
    std::atomic<float>* lfoAmountParam = nullptr;
    std::atomic<float>* lfoTargetParam = nullptr;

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
    // Last rendered envelope sample. Note-on resets oscillator phase only while this is closed.
    float envelopeLevel = 0.0f;
    // Set in bypass. The next processBlock starts the attack from 0 if a note is still held.
    bool startEnvelopeAfterBypass = false;
    bool clearOutputPeak = false;

    AmplitudeEnvelope amplitudeEnvelope;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> levelSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> tuneSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> sustainSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> cutoffSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> resonanceSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> lfoRateSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> lfoAmountSmoothed;
    // One-hot mix. A target change ramps over paramSmoothSeconds so the
    // handoff does not step the cutoff, pitch, or gain.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> lfoCutoffMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> lfoPitchMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> lfoVolumeMix;

    // Free-running. Note-on does not reset it: the panel has no retrigger control.
    double lfoPhase = 0.0;
    float currentLfo = 0.0f;
    float currentTremoloGain = 1.0f;
    std::atomic<float> lfoModulation { 0.0f };
    std::atomic<float> tremoloGain { 1.0f };

    // Mono TPT low-pass. The oscillator is mono, so one channel is enough;
    // the filtered sample is copied to every output channel.
    juce::dsp::StateVariableTPTFilter<float> lowpassFilter;
    float appliedCutoffHz = -1.0f;
    float appliedResonance = -1.0f;

    std::atomic<float> outputPeak { 0.0f };

    static constexpr float paramSmoothSeconds = 0.02f;
    static constexpr float filterTailSeconds = 1.0f;
    static constexpr float outputGain = 0.2f;
    // Phase is "open" above this. Below it a reset is inaudible.
    static constexpr float ampOpenThreshold = 1.0e-4f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MySynthAudioProcessor)
};
