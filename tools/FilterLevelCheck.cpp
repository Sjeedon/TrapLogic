#include "PluginProcessor.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>

namespace
{
    constexpr double sampleRate = 44100.0;
    constexpr int blockSize = 256;

    void setRealValue (MySynthAudioProcessor& processor, const char* paramId, float realValue)
    {
        auto* parameter = dynamic_cast<juce::RangedAudioParameter*> (
            processor.getAPVTS().getParameter (paramId));

        if (parameter == nullptr)
        {
            std::cerr << "missing parameter " << paramId << '\n';
            std::exit (1);
        }

        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    struct VoiceStats
    {
        float sustainPeak = 0.0f;
        float tailAfterSoundOff = 0.0f;
        float beforeLegato = 0.0f;
        float afterLegato = 0.0f;
    };

    float bufferPeak (const juce::AudioBuffer<float>& buffer, int firstSample, int numSamples)
    {
        float peak = 0.0f;
        const int last = juce::jmin (buffer.getNumSamples(), firstSample + numSamples);

        for (int i = firstSample; i < last; ++i)
            peak = std::max (peak, std::abs (buffer.getSample (0, i)));

        return peak;
    }

    void render (MySynthAudioProcessor& processor,
                 juce::AudioBuffer<float>& buffer,
                 juce::MidiBuffer& midi,
                 int numBlocks,
                 float& peak)
    {
        for (int block = 0; block < numBlocks; ++block)
        {
            processor.processBlock (buffer, midi);
            midi.clear();
            peak = std::max (peak, bufferPeak (buffer, 0, buffer.getNumSamples()));
        }
    }

    VoiceStats measureVoice (int waveform, int midiNote, float level, float resonance, float cutoffHz)
    {
        MySynthAudioProcessor processor;
        processor.setRateAndBufferSizeDetails (sampleRate, blockSize);
        setRealValue (processor, MySynthAudioProcessor::paramOscWaveform, (float) waveform);
        setRealValue (processor, MySynthAudioProcessor::paramOscTune, 0.0f);
        setRealValue (processor, MySynthAudioProcessor::paramOscLevel, level);
        setRealValue (processor, MySynthAudioProcessor::paramFilterCutoff, cutoffHz);
        setRealValue (processor, MySynthAudioProcessor::paramFilterResonance, resonance);
        processor.prepareToPlay (sampleRate, blockSize);

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        VoiceStats stats;

        midi.addEvent (juce::MidiMessage::noteOn (1, midiNote, 1.0f), 0);
        const int sustainBlocks = (int) std::ceil (sampleRate * 1.5 / blockSize);
        render (processor, buffer, midi, sustainBlocks, stats.sustainPeak);

        // Legato: a second note-on must not clear the filter.
        stats.beforeLegato = std::abs (buffer.getSample (0, blockSize - 1));
        const int legatoNote = midiNote + 7;
        midi.addEvent (juce::MidiMessage::noteOn (1, legatoNote, 1.0f), 0);
        processor.processBlock (buffer, midi);
        midi.clear();
        stats.afterLegato = std::abs (buffer.getSample (0, 0));

        // All Sound Off at sample 64. Samples from there on, and the next 0.6 s, must be silent.
        constexpr int panicSample = 64;
        midi.addEvent (juce::MidiMessage::allSoundOff (1), panicSample);
        processor.processBlock (buffer, midi);
        midi.clear();
        stats.tailAfterSoundOff = bufferPeak (buffer, panicSample, blockSize - panicSample);

        const int tailBlocks = (int) std::ceil (sampleRate * 0.6 / blockSize);
        render (processor, buffer, midi, tailBlocks, stats.tailAfterSoundOff);

        return stats;
    }

    float measureNotesOffTail (int waveform, int midiNote, float cutoffHz)
    {
        MySynthAudioProcessor processor;
        processor.setRateAndBufferSizeDetails (sampleRate, blockSize);
        setRealValue (processor, MySynthAudioProcessor::paramOscWaveform, (float) waveform);
        setRealValue (processor, MySynthAudioProcessor::paramOscLevel, 1.0f);
        setRealValue (processor, MySynthAudioProcessor::paramFilterCutoff, cutoffHz);
        setRealValue (processor, MySynthAudioProcessor::paramFilterResonance, 1.0f);
        processor.prepareToPlay (sampleRate, blockSize);

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        float ignoredPeak = 0.0f;

        midi.addEvent (juce::MidiMessage::noteOn (1, midiNote, 1.0f), 0);
        render (processor, buffer, midi, (int) std::ceil (sampleRate * 0.5 / blockSize), ignoredPeak);

        constexpr int panicSample = 64;
        midi.addEvent (juce::MidiMessage::allNotesOff (1), panicSample);
        processor.processBlock (buffer, midi);
        midi.clear();

        float tail = bufferPeak (buffer, panicSample, blockSize - panicSample);
        render (processor, buffer, midi, (int) std::ceil (sampleRate * 0.6 / blockSize), tail);
        return tail;
    }
}

int main()
{
    const char* names[] = { "sine", "saw", "square", "triangle" };
    const int notes[] = { 36, 48, 60, 69, 81 };
    bool failed = false;

    std::cout << "waveform note cutoffHz resonance level sustainPeak tailSoundOff tailNotesOff beforeLegato afterLegato\n";

    for (int waveform = 0; waveform < 4; ++waveform)
    {
        for (int note : notes)
        {
            const float cutoff = (float) juce::MidiMessage::getMidiNoteInHertz (note);
            const auto stats = measureVoice (waveform, note, 1.0f, 1.0f, cutoff);
            const float notesOffTail = measureNotesOffTail (waveform, note, cutoff);

            std::cout << names[waveform]
                      << ' ' << note
                      << ' ' << cutoff
                      << " 1 1 "
                      << stats.sustainPeak
                      << ' ' << stats.tailAfterSoundOff
                      << ' ' << notesOffTail
                      << ' ' << stats.beforeLegato
                      << ' ' << stats.afterLegato
                      << '\n';

            if (stats.sustainPeak > 1.0f
                || stats.tailAfterSoundOff > 1.0e-5f
                || notesOffTail > 1.0e-5f
                || (stats.beforeLegato > 0.2f && stats.afterLegato < stats.beforeLegato * 0.25f))
                failed = true;
        }
    }

    std::cout << "\nresonance sweep (sine and square, note 69, level 1, cutoff = note)\n";
    std::cout << "waveform resonance peak\n";

    const float cutoff69 = (float) juce::MidiMessage::getMidiNoteInHertz (69);
    float previousSine = -1.0f;
    float previousSquare = -1.0f;

    for (float resonance : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
    {
        for (int waveform : { 0, 2 })
        {
            const auto stats = measureVoice (waveform, 69, 1.0f, resonance, cutoff69);
            std::cout << names[waveform] << ' ' << resonance << ' ' << stats.sustainPeak << '\n';

            float& previous = waveform == 0 ? previousSine : previousSquare;

            if (previous >= 0.0f && stats.sustainPeak <= previous)
                failed = true;

            previous = stats.sustainPeak;
        }
    }

    std::cout << (failed ? "\nFAIL\n" : "\nPASS\n");
    return failed ? 1 : 0;
}
