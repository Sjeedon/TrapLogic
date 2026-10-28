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

    struct OscillatorLevel
    {
        float densePeak = 0.0f;
        float streamPeak = 0.0f;
        float rms = 0.0f;
    };

    // Dense phase grid catches a one-sample spike that the running phase can miss
    // when a discontinuity lands between samples. The stream is what the synth plays.
    OscillatorLevel measureOscillator (int waveform, double frequency, double sr)
    {
        const double twoPi = juce::MathConstants<double>::twoPi;
        const double increment = twoPi * frequency / sr;
        OscillatorLevel level;

        constexpr int denseSteps = 20000;

        for (int i = 0; i < denseSteps; ++i)
        {
            const double t = (double) i / (double) denseSteps;
            const float y = MySynthAudioProcessor::renderOscillatorSample (t * twoPi, increment, waveform);
            level.densePeak = std::max (level.densePeak, std::abs (y));
        }

        constexpr int streamSamples = 16384;
        double energy = 0.0;
        double phase = 0.0;

        for (int i = 0; i < streamSamples; ++i)
        {
            const float y = MySynthAudioProcessor::renderOscillatorSample (phase, increment, waveform);
            level.streamPeak = std::max (level.streamPeak, std::abs (y));
            energy += (double) y * (double) y;
            phase += increment;

            while (phase >= twoPi)
                phase -= twoPi;
        }

        level.rms = (float) std::sqrt (energy / (double) streamSamples);
        return level;
    }

    // Mean-square error against the truncated Fourier triangle (odd harmonics below Nyquist).
    float triangleBandlimitNmse (int samplesPerCycle, int cycles)
    {
        const double twoPi = juce::MathConstants<double>::twoPi;
        const double pi = juce::MathConstants<double>::pi;
        const double increment = twoPi / (double) samplesPerCycle;
        const int nyquist = samplesPerCycle / 2;
        double errorEnergy = 0.0;
        double referenceEnergy = 0.0;

        for (int cycle = 0; cycle < cycles; ++cycle)
        {
            for (int i = 0; i < samplesPerCycle; ++i)
            {
                const double t = (double) i / (double) samplesPerCycle;
                const float y = MySynthAudioProcessor::renderOscillatorSample (t * twoPi, increment, 3);

                double ideal = 0.0;

                for (int harmonic = 1; harmonic < nyquist; harmonic += 2)
                    ideal += std::cos (twoPi * (double) harmonic * t)
                             / (double) (harmonic * harmonic);

                ideal *= -8.0 / (pi * pi);

                const double diff = (double) y - ideal;
                errorEnergy += diff * diff;
                referenceEnergy += ideal * ideal;
            }
        }

        return referenceEnergy > 0.0 ? (float) (errorEnergy / referenceEnergy) : 0.0f;
    }

    bool oscillatorCheckFailed()
    {
        const char* names[] = { "sine", "saw", "square", "triangle" };
        const int notes[] = { 36, 48, 60, 69, 81, 96, 108 };
        const double rates[] = { 44100.0, 48000.0 };
        bool failed = false;

        std::cout << "\noscillator levels (pre-filter, peak should stay within about +/-1)\n";
        std::cout << "osc sr waveform note freq densePeak streamPeak rms dBvsSaw\n";

        for (double sr : rates)
        {
            for (int note : notes)
            {
                const double freq = juce::MidiMessage::getMidiNoteInHertz (note);
                const auto saw = measureOscillator (1, freq, sr);

                for (int waveform = 0; waveform < 4; ++waveform)
                {
                    const auto level = waveform == 1 ? saw : measureOscillator (waveform, freq, sr);
                    const float dbVsSaw = 20.0f * std::log10 (level.rms / saw.rms);

                    std::cout << "osc " << sr
                              << ' ' << names[waveform]
                              << ' ' << note
                              << ' ' << freq
                              << ' ' << level.densePeak
                              << ' ' << level.streamPeak
                              << ' ' << level.rms
                              << ' ' << dbVsSaw
                              << '\n';

                    if (waveform != 3)
                        continue;

                    const float peak = std::max (level.densePeak, level.streamPeak);

                    // C2..C8. Above that the PolyBLEP saw sheds more energy than the
                    // triangle, so an RMS match stops being the right comparison.
                    if (peak > 1.001f || peak < 0.85f || std::abs (dbVsSaw) > 1.0f)
                        failed = true;
                }
            }
        }

        std::cout << "\ntriangle vs bandlimited Fourier series (NMSE)\n";
        std::cout << "alias samplesPerCycle nmse limit\n";

        const struct
        {
            int samplesPerCycle;
            float limit;
        } aliasCases[] = { { 100, 1.0e-4f }, { 20, 1.0e-3f }, { 10, 2.0e-2f } };

        for (const auto& aliasCase : aliasCases)
        {
            const float nmse = triangleBandlimitNmse (aliasCase.samplesPerCycle, 32);
            std::cout << "alias " << aliasCase.samplesPerCycle
                      << ' ' << nmse
                      << ' ' << aliasCase.limit
                      << '\n';

            if (nmse > aliasCase.limit)
                failed = true;
        }

        return failed;
    }

    float bufferPeakAllChannels (const juce::AudioBuffer<float>& buffer)
    {
        float peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                peak = std::max (peak, std::abs (buffer.getSample (channel, i)));

        return peak;
    }

    void prepareOpenVoice (MySynthAudioProcessor& processor, int waveform)
    {
        processor.setRateAndBufferSizeDetails (sampleRate, blockSize);
        setRealValue (processor, MySynthAudioProcessor::paramOscWaveform, (float) waveform);
        setRealValue (processor, MySynthAudioProcessor::paramOscTune, 0.0f);
        setRealValue (processor, MySynthAudioProcessor::paramOscLevel, 1.0f);
        setRealValue (processor, MySynthAudioProcessor::paramFilterCutoff, 20000.0f);
        setRealValue (processor, MySynthAudioProcessor::paramFilterResonance, 0.0f);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    float runBypassed (MySynthAudioProcessor& processor, juce::MidiBuffer& midi, int blocks)
    {
        juce::AudioBuffer<float> buffer (2, blockSize);
        float peak = 0.0f;

        for (int i = 0; i < blocks; ++i)
        {
            processor.processBlockBypassed (buffer, midi);
            midi.clear();
            peak = std::max (peak, bufferPeakAllChannels (buffer));
        }

        return peak;
    }

    struct ToneFit
    {
        float peak = 0.0f;
        double note60 = 0.0;
        double note67 = 0.0;
    };

    ToneFit renderToneFit (MySynthAudioProcessor& processor, int blocks)
    {
        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        const double twoPi = juce::MathConstants<double>::twoPi;
        const double f60 = juce::MidiMessage::getMidiNoteInHertz (60);
        const double f67 = juce::MidiMessage::getMidiNoteInHertz (67);
        double a60 = 0.0, b60 = 0.0, a67 = 0.0, b67 = 0.0;
        ToneFit fit;
        int n = 0;

        for (int block = 0; block < blocks; ++block)
        {
            processor.processBlock (buffer, midi);

            for (int i = 0; i < blockSize; ++i)
            {
                const float x = buffer.getSample (0, i);
                fit.peak = std::max (fit.peak, std::abs (x));
                const double t = (double) n / sampleRate;
                a60 += (double) x * std::sin (twoPi * f60 * t);
                b60 += (double) x * std::cos (twoPi * f60 * t);
                a67 += (double) x * std::sin (twoPi * f67 * t);
                b67 += (double) x * std::cos (twoPi * f67 * t);
                ++n;
            }
        }

        fit.note60 = a60 * a60 + b60 * b60;
        fit.note67 = a67 * a67 + b67 * b67;
        return fit;
    }

    bool bypassCheckFailed()
    {
        constexpr float silence = 1.0e-5f;
        constexpr float audible = 0.15f;
        bool failed = false;

        std::cout << "\nbypass MIDI (level 1, cutoff 20 kHz, resonance 0)\n";
        std::cout << "bypass case duringPeak firstAfter laterPeak noteActive fit60 fit67\n";

        auto report = [&] (const char* name, float during, float firstAfter, float later,
                           bool active, double fit60, double fit67, bool caseFailed)
        {
            std::cout << "bypass " << name
                      << ' ' << during
                      << ' ' << firstAfter
                      << ' ' << later
                      << ' ' << (active ? 1 : 0)
                      << ' ' << fit60
                      << ' ' << fit67
                      << '\n';

            if (caseFailed)
                failed = true;
        };

        {
            MySynthAudioProcessor processor;
            prepareOpenVoice (processor, 3);
            juce::AudioBuffer<float> buffer (2, blockSize);
            juce::MidiBuffer midi;
            float ignored = 0.0f;

            midi.addEvent (juce::MidiMessage::noteOn (1, 60, 1.0f), 0);
            render (processor, buffer, midi, 8, ignored);

            midi.addEvent (juce::MidiMessage::noteOff (1, 60), 48);
            const float during = runBypassed (processor, midi, 1);
            const bool active = processor.isNoteActive();
            float firstAfter = 0.0f;
            float later = 0.0f;
            render (processor, buffer, midi, 1, firstAfter);
            render (processor, buffer, midi, 8, later);

            report ("triangle-noteoff", during, firstAfter, later, active, 0.0, 0.0,
                    during > silence || firstAfter > silence || later > silence || active
                        || processor.isNoteActive());
        }

        {
            MySynthAudioProcessor processor;
            prepareOpenVoice (processor, 0);
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, 69, 1.0f), 30);
            const float during = runBypassed (processor, midi, 1);
            const bool active = processor.isNoteActive();
            juce::AudioBuffer<float> buffer (2, blockSize);
            float firstAfter = 0.0f;
            float later = 0.0f;
            render (processor, buffer, midi, 1, firstAfter);
            render (processor, buffer, midi, 8, later);

            report ("sine-noteon", during, firstAfter, later, active, 0.0, 0.0,
                    during > silence || ! active || firstAfter < audible || later < audible
                        || ! processor.isNoteActive());
        }

        {
            MySynthAudioProcessor processor;
            prepareOpenVoice (processor, 0);
            juce::AudioBuffer<float> buffer (2, blockSize);
            juce::MidiBuffer midi;
            float before = 0.0f;
            midi.addEvent (juce::MidiMessage::noteOn (1, 69, 1.0f), 0);
            render (processor, buffer, midi, 8, before);

            const float during = runBypassed (processor, midi, 4);
            const bool active = processor.isNoteActive();
            float firstAfter = 0.0f;
            float later = 0.0f;
            render (processor, buffer, midi, 1, firstAfter);
            render (processor, buffer, midi, 8, later);

            report ("sine-held", during, firstAfter, later, active, 0.0, 0.0,
                    before < audible || during > silence || ! active
                        || firstAfter < audible || later < audible);
        }

        {
            MySynthAudioProcessor processor;
            prepareOpenVoice (processor, 0);
            juce::AudioBuffer<float> buffer (2, blockSize);
            juce::MidiBuffer midi;
            float ignored = 0.0f;

            midi.addEvent (juce::MidiMessage::noteOn (1, 60, 1.0f), 0);
            render (processor, buffer, midi, 4, ignored);
            midi.addEvent (juce::MidiMessage::noteOn (1, 67, 1.0f), 0);
            render (processor, buffer, midi, 4, ignored);

            midi.addEvent (juce::MidiMessage::noteOff (1, 67), 10);
            const float during = runBypassed (processor, midi, 1);
            const bool active = processor.isNoteActive();
            const auto fit = renderToneFit (processor, 20);

            report ("release-top", during, fit.peak, fit.peak, active, fit.note60, fit.note67,
                    during > silence || ! active || fit.peak < audible
                        || fit.note60 < fit.note67 * 10.0);
        }

        {
            MySynthAudioProcessor processor;
            prepareOpenVoice (processor, 0);
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, 64, 1.0f), 0);
            midi.addEvent (juce::MidiMessage::noteOff (1, 64), 180);
            const float during = runBypassed (processor, midi, 1);
            const bool active = processor.isNoteActive();
            juce::AudioBuffer<float> buffer (2, blockSize);
            float firstAfter = 0.0f;
            float later = 0.0f;
            render (processor, buffer, midi, 1, firstAfter);
            render (processor, buffer, midi, 4, later);

            report ("on-off-same-block", during, firstAfter, later, active, 0.0, 0.0,
                    during > silence || active || firstAfter > silence || later > silence);
        }

        // Largest sample-to-sample step as bypass ends with a note still held.
        // Previous sample is silence. The window is the first 8 samples, which
        // is where a snapped amp jumps and where the 5 ms ramp is still small.
        std::cout << "\nunbypass onset step (held note, cutoff 20 kHz, resonance 0, level 1)\n";
        std::cout << "unbypass waveform worstFirstStep worstEarlyStep offset laterPeak\n";

        const char* waveformNames[] = { "sine", "saw", "square", "triangle" };
        constexpr int earlySamples = 8;
        constexpr float onsetLimit = 0.05f;

        for (int waveform = 0; waveform < 4; ++waveform)
        {
            float worstFirst = 0.0f;
            float worstEarly = 0.0f;
            int worstOffset = 0;
            float laterAtWorst = 0.0f;
            bool stayedActive = true;

            for (int offset = 0; offset < 100; offset += 4)
            {
                MySynthAudioProcessor processor;
                prepareOpenVoice (processor, waveform);
                juce::AudioBuffer<float> buffer (2, blockSize);
                juce::MidiBuffer midi;
                float ignored = 0.0f;

                midi.addEvent (juce::MidiMessage::noteOn (1, 69, 1.0f), offset);
                render (processor, buffer, midi, 8, ignored);

                const float during = runBypassed (processor, midi, 3);
                stayedActive = stayedActive && processor.isNoteActive();

                processor.processBlock (buffer, midi);
                midi.clear();

                const float first = std::abs (buffer.getSample (0, 0));
                float early = first;
                float previous = 0.0f;

                for (int i = 0; i < earlySamples; ++i)
                {
                    const float x = buffer.getSample (0, i);
                    early = std::max (early, std::abs (x - previous));
                    previous = x;
                }

                float later = bufferPeakAllChannels (buffer);
                render (processor, buffer, midi, 8, later);

                worstFirst = std::max (worstFirst, first);

                if (early > worstEarly)
                {
                    worstEarly = early;
                    worstOffset = offset;
                    laterAtWorst = later;
                }

                if (during > silence || first > onsetLimit || early > onsetLimit || later < audible)
                    failed = true;
            }

            std::cout << "unbypass " << waveformNames[waveform]
                      << ' ' << worstFirst
                      << ' ' << worstEarly
                      << ' ' << worstOffset
                      << ' ' << laterAtWorst
                      << '\n';

            if (! stayedActive)
                failed = true;
        }

        return failed;
    }
}

int main()
{
    const char* names[] = { "sine", "saw", "square", "triangle" };
    const int notes[] = { 36, 48, 60, 69, 81 };
    const bool oscillatorsFailed = oscillatorCheckFailed();
    const bool bypassFailed = bypassCheckFailed();
    bool failed = oscillatorsFailed || bypassFailed;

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
