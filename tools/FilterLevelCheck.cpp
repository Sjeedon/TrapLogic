#include "PluginProcessor.h"
#include "UI/TrapLogicControls.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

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

    // Old checks describe the unmodulated voice. Amount 0 is the closed LFO.
    void silenceLfo (MySynthAudioProcessor& processor)
    {
        setRealValue (processor, MySynthAudioProcessor::paramLfoAmount, 0.0f);
        setRealValue (processor, MySynthAudioProcessor::paramLfoTarget, 0.0f);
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
        silenceLfo (processor);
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
        silenceLfo (processor);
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
        silenceLfo (processor);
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

    struct StateWriter : MySynthAudioProcessor
    {
        void write (const juce::XmlElement& xml, juce::MemoryBlock& dest)
        {
            copyXmlToBinary (xml, dest);
        }
    };

    float rawParam (MySynthAudioProcessor& processor, const char* paramId)
    {
        auto* value = processor.getAPVTS().getRawParameterValue (paramId);
        return value != nullptr ? value->load() : -1.0f;
    }

    bool nearValue (float actual, float expected)
    {
        const float tolerance = std::max (1.0e-4f, std::abs (expected) * 1.0e-3f);
        return std::abs (actual - expected) <= tolerance;
    }

    void prepareEnvelopeVoice (MySynthAudioProcessor& processor,
                               int waveform,
                               float attack,
                               float decay,
                               float sustain,
                               float release,
                               float cutoffHz,
                               float resonance)
    {
        processor.setRateAndBufferSizeDetails (sampleRate, blockSize);
        setRealValue (processor, MySynthAudioProcessor::paramOscWaveform, (float) waveform);
        setRealValue (processor, MySynthAudioProcessor::paramOscTune, 0.0f);
        setRealValue (processor, MySynthAudioProcessor::paramOscLevel, 1.0f);
        setRealValue (processor, MySynthAudioProcessor::paramFilterCutoff, cutoffHz);
        setRealValue (processor, MySynthAudioProcessor::paramFilterResonance, resonance);
        setRealValue (processor, MySynthAudioProcessor::paramEnvAttack, attack);
        setRealValue (processor, MySynthAudioProcessor::paramEnvDecay, decay);
        setRealValue (processor, MySynthAudioProcessor::paramEnvSustain, sustain);
        setRealValue (processor, MySynthAudioProcessor::paramEnvRelease, release);
        silenceLfo (processor);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    std::vector<float> recordSamples (MySynthAudioProcessor& processor,
                                      const juce::MidiBuffer& midi,
                                      int totalSamples)
    {
        std::vector<float> recorded;
        recorded.reserve ((size_t) std::max (0, totalSamples));
        juce::AudioBuffer<float> buffer (2, blockSize);
        int rendered = 0;

        while (rendered < totalSamples)
        {
            juce::MidiBuffer blockMidi;

            for (const auto metadata : midi)
            {
                const int position = metadata.samplePosition;

                if (position >= rendered && position < rendered + blockSize)
                    blockMidi.addEvent (metadata.getMessage(), position - rendered);
            }

            processor.processBlock (buffer, blockMidi);

            const int count = std::min (blockSize, totalSamples - rendered);

            for (int i = 0; i < count; ++i)
                recorded.push_back (buffer.getSample (0, i));

            rendered += blockSize;
        }

        return recorded;
    }

    float windowPeak (const std::vector<float>& samples, int start, int width)
    {
        float peak = 0.0f;
        const int end = std::min ((int) samples.size(), start + width);

        for (int i = std::max (0, start); i < end; ++i)
            peak = std::max (peak, std::abs (samples[(size_t) i]));

        return peak;
    }

    // First sample whose absolute value reaches `threshold`, or -1.
    // A 128-sample window peak used to return the window start, about 2.2 ms early.
    int firstSampleAtLeast (const std::vector<float>& samples, float threshold)
    {
        for (int i = 0; i < (int) samples.size(); ++i)
            if (std::abs (samples[(size_t) i]) >= threshold)
                return i;

        return -1;
    }

    int firstWindowAtMost (const std::vector<float>& samples, int start, float threshold, int width)
    {
        if (width <= 0)
            return -1;

        for (int i = std::max (0, start); i + width <= (int) samples.size(); ++i)
            if (windowPeak (samples, i, width) <= threshold)
                return i;

        return -1;
    }

    bool envelopeCheckFailed()
    {
        bool failed = false;
        constexpr int cycle = 128;
        auto expect = [&failed] (bool ok, const char* why)
        {
            if (! ok)
            {
                std::cout << "envelope FAIL " << why << '\n';
                failed = true;
            }
        };

        std::cout << "\nenvelope parameters\n";
        std::cout << "param id start end default centre automatable\n";

        {
            MySynthAudioProcessor processor;
            const char* ids[] = {
                MySynthAudioProcessor::paramEnvAttack,
                MySynthAudioProcessor::paramEnvDecay,
                MySynthAudioProcessor::paramEnvSustain,
                MySynthAudioProcessor::paramEnvRelease
            };

            for (const char* id : ids)
            {
                auto* parameter = dynamic_cast<juce::RangedAudioParameter*> (
                    processor.getAPVTS().getParameter (id));

                if (parameter == nullptr)
                {
                    expect (false, "missing parameter");
                    continue;
                }

                const auto& range = parameter->getNormalisableRange();
                const float centre = range.convertFrom0to1 (0.5f);
                const float stored = rawParam (processor, id);

                std::cout << "param " << id
                          << ' ' << range.start
                          << ' ' << range.end
                          << ' ' << stored
                          << ' ' << centre
                          << ' ' << (parameter->isAutomatable() ? 1 : 0)
                          << '\n';

                expect (parameter->isAutomatable(), "not automatable");
                expect (parameter->getParameterID() == id, "id mismatch");
            }

            const double tail = processor.getTailLengthSeconds();
            std::cout << "tailSeconds " << tail << '\n';
            expect (tail + 1.0e-6 >= (double) MySynthAudioProcessor::envTimeMaxSeconds, "tail shorter than max release");
            expect (tail > 1.0, "tail still fixed at 1s");

            std::cout << "\nenvelope time text\n";
            std::cout << "id seconds knob host label\n";

            const float readoutSeconds[] = { 0.001f, 0.005f, 0.070f, 0.250f, 5.0f };
            const char* timeIds[] = {
                MySynthAudioProcessor::paramEnvAttack,
                MySynthAudioProcessor::paramEnvDecay,
                MySynthAudioProcessor::paramEnvRelease
            };

            for (const char* id : timeIds)
            {
                auto* parameter = dynamic_cast<juce::RangedAudioParameter*> (
                    processor.getAPVTS().getParameter (id));

                if (parameter == nullptr)
                {
                    expect (false, "missing time parameter");
                    continue;
                }

                for (float seconds : readoutSeconds)
                {
                    setRealValue (processor, id, seconds);
                    const float stored = parameter->convertFrom0to1 (parameter->getValue());
                    const auto knob = NeoKnob::formatEnvelopeSeconds ((double) stored);
                    const auto host = parameter->getText (parameter->getValue(), 0);
                    const auto parsed = NeoKnob::parseEnvelopeSeconds (host);

                    std::cout << "timeText " << id
                              << " seconds " << seconds
                              << " knob \"" << knob.toRawUTF8()
                              << "\" host \"" << host.toRawUTF8()
                              << "\" label \"" << parameter->getLabel().toRawUTF8()
                              << "\"\n";

                    expect (host == knob, "knob and host time text differ");
                    expect (parameter->getLabel().isEmpty(), "time label would be appended to the unit");
                    expect (NeoKnob::formatEnvelopeSeconds ((double) parsed) == host, "time text did not parse");
                }
            }
        }

        std::cout << "\nenvelope timing (sine, level 1, cutoff 20 kHz, resonance 0)\n";
        std::cout << "stage label paramSeconds measuredSeconds expectedSeconds\n";

        auto measureAttack = [&] (float attackSeconds)
        {
            MySynthAudioProcessor processor;
            prepareEnvelopeVoice (processor, 0, attackSeconds, 0.40f, 1.0f, 0.20f, 20000.0f, 0.0f);
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, 69, 1.0f), 0);

            const int total = (int) std::ceil (sampleRate * (attackSeconds + 0.25));
            const auto samples = recordSamples (processor, midi, total);
            const int settledAt = (int) std::llround (sampleRate * (attackSeconds + 0.12));
            const float settled = windowPeak (samples, settledAt, cycle);
            const float threshold = settled * 0.90f;
            const int hit = firstSampleAtLeast (samples, threshold);
            const double measured = hit < 0 ? -1.0 : (double) hit / sampleRate;
            const double expected = 0.90 * (double) attackSeconds;

            std::cout << "stage attack " << attackSeconds
                      << ' ' << measured
                      << ' ' << expected
                      << '\n';
            std::cout << "attack90 settingMs " << (attackSeconds * 1000.0)
                      << " measuredMs " << (hit < 0 ? -1.0 : measured * 1000.0)
                      << " sample " << hit
                      << " expectedMs " << (expected * 1000.0)
                      << '\n';

            const double tolerance = std::max (0.012, expected * 0.15);
            expect (hit >= 0 && std::abs (measured - expected) <= tolerance, "attack time");
            expect (settled > 0.15f, "attack never reached full level");
            return measured;
        };

        const double shortAttack = measureAttack (0.020f);
        const double longAttack = measureAttack (0.100f);
        expect (longAttack > shortAttack * 3.0, "longer attack was not slower");

        auto measureRelease = [&] (float releaseSeconds)
        {
            MySynthAudioProcessor processor;
            prepareEnvelopeVoice (processor, 0, 0.005f, 0.05f, 1.0f, releaseSeconds, 20000.0f, 0.0f);
            constexpr int noteOffAt = 8820; // 0.2 s
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, 69, 1.0f), 0);
            midi.addEvent (juce::MidiMessage::noteOff (1, 69), noteOffAt);

            const int total = noteOffAt + (int) std::ceil (sampleRate * (releaseSeconds + 0.08));
            const auto samples = recordSamples (processor, midi, total);
            const float before = windowPeak (samples, noteOffAt - cycle, cycle);
            const int hit = firstWindowAtMost (samples, noteOffAt, before * 0.10f, cycle);
            const double measured = hit < 0 ? -1.0 : (double) (hit - noteOffAt) / sampleRate;
            const double expected = 0.90 * (double) releaseSeconds;

            std::cout << "stage release " << releaseSeconds
                      << ' ' << measured
                      << ' ' << expected
                      << '\n';

            const double tolerance = std::max (0.012, expected * 0.15);
            expect (hit >= 0 && std::abs (measured - expected) <= tolerance, "release time");
            const float early = windowPeak (samples, noteOffAt + (int) (sampleRate * releaseSeconds * 0.15), cycle);
            expect (early > before * 0.50f, "release dropped too early");
            return measured;
        };

        const double shortRelease = measureRelease (0.080f);
        const double longRelease = measureRelease (0.300f);
        expect (longRelease > shortRelease * 2.5, "longer release was not slower");

        {
            MySynthAudioProcessor processor;
            constexpr float sustain = 0.45f;
            constexpr float decay = 0.100f;
            prepareEnvelopeVoice (processor, 0, 0.005f, decay, sustain, 0.20f, 20000.0f, 0.0f);
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, 69, 1.0f), 0);
            const auto samples = recordSamples (processor, midi, (int) std::ceil (sampleRate * 0.30));
            const float attackPeak = windowPeak (samples, 0, (int) (sampleRate * 0.040));
            const int settledAt = (int) std::llround (sampleRate * (0.005 + decay + 0.040));
            const float settled = windowPeak (samples, settledAt, cycle);
            const float ratio = attackPeak > 1.0e-6f ? settled / attackPeak : 0.0f;

            std::cout << "stage decay " << decay
                      << " sustain " << sustain
                      << " attackPeak " << attackPeak
                      << " settled " << settled
                      << " ratio " << ratio
                      << '\n';

            expect (attackPeak > 0.12f, "decay test never opened");
            expect (ratio > 0.34f && ratio < 0.56f, "decay did not settle on sustain");
            expect (settled < attackPeak * 0.75f, "decay did not fall");
        }

        std::cout << "\nretrigger and legato boundary step (level 1, cutoff 20 kHz, resonance 0)\n";
        std::cout << "step kind waveform worstStep\n";

        const char* waveformNames[] = { "sine", "saw", "square", "triangle" };

        for (int waveform = 0; waveform < 4; ++waveform)
        {
            float worstRetrigger = 0.0f;
            float worstLegato = 0.0f;
            float worstReleaseRetrigger = 0.0f;

            for (int offset = 1; offset < 180; offset += 5)
            {
                const int event = 9000 + offset;

                {
                    MySynthAudioProcessor processor;
                    prepareEnvelopeVoice (processor, waveform, 0.005f, 0.20f, 0.70f, 0.20f, 20000.0f, 0.0f);
                    juce::MidiBuffer midi;
                    midi.addEvent (juce::MidiMessage::noteOn (1, 69, 1.0f), 0);
                    midi.addEvent (juce::MidiMessage::noteOn (1, 69, 1.0f), event);
                    const auto samples = recordSamples (processor, midi, event + cycle);
                    const float step = std::abs (samples[(size_t) event] - samples[(size_t) (event - 1)]);
                    worstRetrigger = std::max (worstRetrigger, step);
                    expect (windowPeak (samples, event, (int) (sampleRate * 0.020)) > 0.05f, "retrigger went silent");
                }

                {
                    MySynthAudioProcessor processor;
                    prepareEnvelopeVoice (processor, waveform, 0.005f, 0.20f, 0.70f, 0.20f, 20000.0f, 0.0f);
                    juce::MidiBuffer midi;
                    midi.addEvent (juce::MidiMessage::noteOn (1, 60, 1.0f), 0);
                    midi.addEvent (juce::MidiMessage::noteOn (1, 67, 1.0f), event);
                    const auto samples = recordSamples (processor, midi, event + cycle);
                    const float step = std::abs (samples[(size_t) event] - samples[(size_t) (event - 1)]);
                    worstLegato = std::max (worstLegato, step);
                    expect (windowPeak (samples, event, (int) (sampleRate * 0.020)) > 0.05f, "legato went silent");
                }

                {
                    MySynthAudioProcessor processor;
                    prepareEnvelopeVoice (processor, waveform, 0.005f, 0.05f, 1.0f, 0.20f, 20000.0f, 0.0f);
                    juce::MidiBuffer midi;
                    midi.addEvent (juce::MidiMessage::noteOn (1, 69, 1.0f), 0);
                    midi.addEvent (juce::MidiMessage::noteOff (1, 69), event - 1500);
                    midi.addEvent (juce::MidiMessage::noteOn (1, 69, 1.0f), event);
                    const auto samples = recordSamples (processor, midi, event + cycle);
                    const float step = std::abs (samples[(size_t) event] - samples[(size_t) (event - 1)]);
                    worstReleaseRetrigger = std::max (worstReleaseRetrigger, step);
                }
            }

            std::cout << "step retrigger " << waveformNames[waveform] << ' ' << worstRetrigger << '\n';
            std::cout << "step legato " << waveformNames[waveform] << ' ' << worstLegato << '\n';
            std::cout << "step releaseRetrigger " << waveformNames[waveform] << ' ' << worstReleaseRetrigger << '\n';

            if (waveform == 0 || waveform == 3)
            {
                expect (worstRetrigger < 0.05f, "retrigger step");
                expect (worstLegato < 0.05f, "legato step");
                expect (worstReleaseRetrigger < 0.05f, "release retrigger step");
            }
        }

        {
            MySynthAudioProcessor processor;
            prepareEnvelopeVoice (processor, 0, 0.005f, 0.20f, 0.80f, 0.180f, 20000.0f, 0.0f);
            juce::MidiBuffer midi;
            constexpr int secondOn = 5000;
            constexpr int topOff = 10000;
            constexpr int lastOff = 15000;
            midi.addEvent (juce::MidiMessage::noteOn (1, 60, 1.0f), 0);
            midi.addEvent (juce::MidiMessage::noteOn (1, 67, 1.0f), secondOn);
            midi.addEvent (juce::MidiMessage::noteOff (1, 67), topOff);
            midi.addEvent (juce::MidiMessage::noteOff (1, 60), lastOff);
            const auto samples = recordSamples (processor, midi, lastOff + (int) std::ceil (sampleRate * 0.28));
            const float whileOverlapHeld = windowPeak (samples, topOff, (int) (sampleRate * 0.040));
            const float releasePeak = windowPeak (samples, lastOff, (int) (sampleRate * 0.020));
            const int releaseDone = lastOff + (int) std::llround (sampleRate * 0.180);
            const float afterRelease = windowPeak (samples, releaseDone, cycle);

            std::cout << "overlap heldAfterTopOff " << whileOverlapHeld
                      << " releasePeak " << releasePeak
                      << " afterRelease " << afterRelease
                      << '\n';

            expect (whileOverlapHeld > 0.08f, "overlapping note-off released the voice");
            expect (releasePeak > 0.05f, "last note-off did not enter release");
            expect (afterRelease < releasePeak * 0.25f, "last note-off did not fall");
        }

        std::cout << "\nall notes off vs all sound off\n";
        std::cout << "panic kind tailPeak laterPeak meter noteActive\n";

        {
            MySynthAudioProcessor processor;
            prepareEnvelopeVoice (processor, 0, 0.005f, 0.05f, 1.0f, 0.200f, 20000.0f, 0.0f);
            constexpr int event = 7000;
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, 69, 1.0f), 0);
            midi.addEvent (juce::MidiMessage::allNotesOff (1), event);
            const int earlyCount = event + (int) std::llround (sampleRate * 0.050);
            auto samples = recordSamples (processor, midi, earlyCount);
            const float meter = processor.getOutputPeak();
            juce::MidiBuffer noMoreMidi;
            const auto rest = recordSamples (processor, noMoreMidi, (int) std::ceil (sampleRate * 0.270));
            samples.insert (samples.end(), rest.begin(), rest.end());
            const float tail = windowPeak (samples, event, (int) (sampleRate * 0.040));
            const float later = windowPeak (samples, event + (int) std::llround (sampleRate * 0.220), cycle);

            std::cout << "panic notesOff " << tail
                      << ' ' << later
                      << ' ' << meter
                      << ' ' << (processor.isNoteActive() ? 1 : 0)
                      << '\n';

            expect (tail > 0.10f, "all notes off had no release tail");
            expect (later < tail * 0.20f, "all notes off tail did not finish");
            expect (! processor.isNoteActive(), "all notes off left the note active");
            expect (meter > 1.0e-4f, "all notes off cleared the meter");
        }

        {
            MySynthAudioProcessor processor;
            prepareEnvelopeVoice (processor, 0, 0.005f, 0.05f, 1.0f, 0.200f, 8000.0f, 1.0f);
            constexpr int event = 7000;
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, 69, 1.0f), 0);
            midi.addEvent (juce::MidiMessage::allSoundOff (1), event);
            const auto samples = recordSamples (processor, midi, event + (int) std::ceil (sampleRate * 0.30));
            const float tail = windowPeak (samples, event, (int) samples.size() - event);
            const float meter = processor.getOutputPeak();

            std::cout << "panic soundOff " << tail
                      << ' ' << tail
                      << ' ' << meter
                      << ' ' << (processor.isNoteActive() ? 1 : 0)
                      << '\n';

            expect (tail < 1.0e-5f, "all sound off did not cut");
            expect (meter < 1.0e-6f, "meter was not cleared on panic");
            expect (! processor.isNoteActive(), "all sound off left the note active");
        }

        std::cout << "\nunbypass with held note\n";
        std::cout << "unbypassEnv attack firstSample earlyStep laterPeak noteActive\n";

        for (float attack : { 0.001f, MySynthAudioProcessor::envAttackDefaultSeconds })
        {
            MySynthAudioProcessor processor;
            prepareEnvelopeVoice (processor, 0, attack, 0.20f, 1.0f, 0.20f, 20000.0f, 0.0f);
            juce::AudioBuffer<float> buffer (2, blockSize);
            juce::MidiBuffer midi;
            float ignored = 0.0f;
            midi.addEvent (juce::MidiMessage::noteOn (1, 69, 1.0f), 16);
            render (processor, buffer, midi, 8, ignored);

            const float during = runBypassed (processor, midi, 3);
            const bool activeDuring = processor.isNoteActive();
            processor.processBlock (buffer, midi);
            midi.clear();

            const float first = std::abs (buffer.getSample (0, 0));
            float early = first;
            float previous = 0.0f;

            for (int i = 0; i < 8; ++i)
            {
                const float sample = buffer.getSample (0, i);
                early = std::max (early, std::abs (sample - previous));
                previous = sample;
            }

            float later = 0.0f;
            render (processor, buffer, midi, 12, later);

            std::cout << "unbypassEnv " << attack
                      << ' ' << first
                      << ' ' << early
                      << ' ' << later
                      << ' ' << (activeDuring ? 1 : 0)
                      << '\n';

            expect (during < 1.0e-5f, "bypass was not silent");
            expect (activeDuring, "held note was dropped during bypass");
            expect (first < 0.02f, "unbypass did not start from 0");
            expect (early < 0.05f, "unbypass onset clicked");
            expect (later > 0.15f, "unbypass held note stayed quiet");
        }

        std::cout << "\nlegacy preset defaults\n";
        std::cout << "preset version attack decay sustain release cutoff level\n";

        auto stripEnvelope = [] (juce::XmlElement& xml)
        {
            for (int i = xml.getNumChildElements(); --i >= 0;)
            {
                auto* child = xml.getChildElement (i);

                if (child != nullptr && child->getStringAttribute ("id").startsWith ("env"))
                    xml.removeChildElement (child, true);
            }
        };

        MySynthAudioProcessor source;
        setRealValue (source, MySynthAudioProcessor::paramEnvAttack, 1.50f);
        setRealValue (source, MySynthAudioProcessor::paramEnvDecay, 2.00f);
        setRealValue (source, MySynthAudioProcessor::paramEnvSustain, 0.15f);
        setRealValue (source, MySynthAudioProcessor::paramEnvRelease, 3.00f);
        setRealValue (source, MySynthAudioProcessor::paramFilterCutoff, 1500.0f);
        setRealValue (source, MySynthAudioProcessor::paramOscLevel, 0.40f);

        {
            juce::MemoryBlock saved;
            source.getStateInformation (saved);
            MySynthAudioProcessor restored;
            setRealValue (restored, MySynthAudioProcessor::paramEnvAttack, 0.20f);
            restored.setStateInformation (saved.getData(), (int) saved.getSize());

            const float attack = rawParam (restored, MySynthAudioProcessor::paramEnvAttack);
            const float cutoff = rawParam (restored, MySynthAudioProcessor::paramFilterCutoff);
            const float level = rawParam (restored, MySynthAudioProcessor::paramOscLevel);
            std::cout << "preset 3 " << attack
                      << ' ' << rawParam (restored, MySynthAudioProcessor::paramEnvDecay)
                      << ' ' << rawParam (restored, MySynthAudioProcessor::paramEnvSustain)
                      << ' ' << rawParam (restored, MySynthAudioProcessor::paramEnvRelease)
                      << ' ' << cutoff
                      << ' ' << level
                      << '\n';

            expect (nearValue (attack, 1.50f), "v3 attack was not restored");
            expect (nearValue (cutoff, 1500.0f), "v3 cutoff was not restored");
            expect (nearValue (level, 0.40f), "v3 level was not restored");
        }

        auto loadLegacy = [&] (int version)
        {
            auto xml = source.getAPVTS().copyState().createXml();
            expect (xml != nullptr, "state xml missing");

            if (xml == nullptr)
                return;

            stripEnvelope (*xml);
            xml->setAttribute ("stateVersion", version);

            juce::MemoryBlock legacy;
            StateWriter {}.write (*xml, legacy);

            MySynthAudioProcessor oldPreset;
            setRealValue (oldPreset, MySynthAudioProcessor::paramEnvAttack, 2.50f);
            setRealValue (oldPreset, MySynthAudioProcessor::paramEnvDecay, 3.00f);
            setRealValue (oldPreset, MySynthAudioProcessor::paramEnvSustain, 0.20f);
            setRealValue (oldPreset, MySynthAudioProcessor::paramEnvRelease, 4.00f);
            setRealValue (oldPreset, MySynthAudioProcessor::paramFilterCutoff, 1000.0f);
            oldPreset.setStateInformation (legacy.getData(), (int) legacy.getSize());

            const float attack = rawParam (oldPreset, MySynthAudioProcessor::paramEnvAttack);
            const float decay = rawParam (oldPreset, MySynthAudioProcessor::paramEnvDecay);
            const float sustain = rawParam (oldPreset, MySynthAudioProcessor::paramEnvSustain);
            const float release = rawParam (oldPreset, MySynthAudioProcessor::paramEnvRelease);
            const float cutoff = rawParam (oldPreset, MySynthAudioProcessor::paramFilterCutoff);
            const int storedVersion = (int) oldPreset.getAPVTS().state.getProperty ("stateVersion");

            std::cout << "preset " << version
                      << ' ' << attack
                      << ' ' << decay
                      << ' ' << sustain
                      << ' ' << release
                      << ' ' << cutoff
                      << ' ' << rawParam (oldPreset, MySynthAudioProcessor::paramOscLevel)
                      << '\n';

            expect (nearValue (attack, MySynthAudioProcessor::envAttackDefaultSeconds), "legacy attack default");
            expect (nearValue (decay, MySynthAudioProcessor::envDecayDefaultSeconds), "legacy decay default");
            expect (nearValue (sustain, MySynthAudioProcessor::envSustainDefault), "legacy sustain default");
            expect (nearValue (release, MySynthAudioProcessor::envReleaseDefaultSeconds), "legacy release default");
            expect (nearValue (cutoff, 1500.0f), "legacy preset changed cutoff");
            expect (storedVersion == MySynthAudioProcessor::stateVersion, "stateVersion was not migrated");

            juce::MemoryBlock resaved;
            oldPreset.getStateInformation (resaved);
            MySynthAudioProcessor again;
            setRealValue (again, MySynthAudioProcessor::paramEnvAttack, 2.0f);
            again.setStateInformation (resaved.getData(), (int) resaved.getSize());
            expect (nearValue (rawParam (again, MySynthAudioProcessor::paramEnvAttack),
                               MySynthAudioProcessor::envAttackDefaultSeconds),
                    "resave lost the legacy default");
        };

        loadLegacy (1);
        loadLegacy (2);

        return failed;
    }

    bool lfoCheckFailed()
    {
        bool failed = false;
        auto expect = [&failed] (bool ok, const char* why)
        {
            if (! ok)
            {
                std::cout << "lfo FAIL " << why << '\n';
                failed = true;
            }
        };

        std::cout << "\nlfo parameters\n";
        std::cout << "param id start end default text label automatable\n";

        {
            MySynthAudioProcessor processor;
            const char* ids[] = {
                MySynthAudioProcessor::paramLfoRate,
                MySynthAudioProcessor::paramLfoAmount,
                MySynthAudioProcessor::paramLfoTarget
            };

            for (const char* id : ids)
            {
                auto* parameter = dynamic_cast<juce::RangedAudioParameter*> (
                    processor.getAPVTS().getParameter (id));

                if (parameter == nullptr)
                {
                    expect (false, "missing parameter");
                    continue;
                }

                const auto& range = parameter->getNormalisableRange();
                const float stored = rawParam (processor, id);
                const auto text = parameter->getText (parameter->getValue(), 0);

                std::cout << "param " << id
                          << ' ' << range.start
                          << ' ' << range.end
                          << ' ' << stored
                          << " \"" << text.toRawUTF8()
                          << "\" \"" << parameter->getLabel().toRawUTF8()
                          << "\" " << (parameter->isAutomatable() ? 1 : 0)
                          << '\n';

                expect (parameter->isAutomatable(), "not automatable");
                expect (parameter->getParameterID() == id, "id mismatch");
            }

            setRealValue (processor, MySynthAudioProcessor::paramLfoRate, 2.5f);
            setRealValue (processor, MySynthAudioProcessor::paramLfoAmount, 0.35f);

            auto* rate = dynamic_cast<juce::RangedAudioParameter*> (
                processor.getAPVTS().getParameter (MySynthAudioProcessor::paramLfoRate));
            auto* amount = dynamic_cast<juce::RangedAudioParameter*> (
                processor.getAPVTS().getParameter (MySynthAudioProcessor::paramLfoAmount));

            expect (rate != nullptr && amount != nullptr, "missing lfo parameter");

            if (rate != nullptr && amount != nullptr)
            {
                const auto rateText = rate->getText (rate->getValue(), 0);
                const auto amountText = amount->getText (amount->getValue(), 0);
                std::cout << "text rate \"" << rateText.toRawUTF8()
                          << "\" amount \"" << amountText.toRawUTF8() << "\"\n";
                expect (rateText == "2.5", "rate text");
                expect (rate->getLabel() == "Hz", "rate label");
                expect (amountText == "0.35", "amount text");
                expect (amount->getLabel().isEmpty(), "amount label");
                expect (nearValue (rate->getNormalisableRange().start, MySynthAudioProcessor::lfoRateMinHz), "rate min");
                expect (nearValue (rate->getNormalisableRange().end, MySynthAudioProcessor::lfoRateMaxHz), "rate max");
                expect (nearValue (rawParam (processor, MySynthAudioProcessor::paramLfoRate),
                                   MySynthAudioProcessor::lfoRateDefaultHz),
                        "rate default");
                expect (nearValue (rawParam (processor, MySynthAudioProcessor::paramLfoAmount),
                                   MySynthAudioProcessor::lfoAmountDefault),
                        "amount default");

                setRealValue (processor, MySynthAudioProcessor::paramLfoRate, 20.0f);
                setRealValue (processor, MySynthAudioProcessor::paramLfoRate, 0.1f);
                expect (rate->getText (rate->getValue(), 0) == "0.1", "slow rate text");
                setRealValue (processor, MySynthAudioProcessor::paramLfoAmount, 0.0f);
                expect (amount->getText (amount->getValue(), 0) == "0.00", "zero amount text");

                auto* target = dynamic_cast<juce::RangedAudioParameter*> (
                    processor.getAPVTS().getParameter (MySynthAudioProcessor::paramLfoTarget));
                expect (target != nullptr, "missing lfo target");

                if (target != nullptr)
                {
                    setRealValue (processor, MySynthAudioProcessor::paramLfoTarget, 0.0f);
                    expect (target->getText (target->getValue(), 0) == "Cutoff", "cutoff target text");
                    setRealValue (processor, MySynthAudioProcessor::paramLfoTarget, 1.0f);
                    expect (target->getText (target->getValue(), 0) == "Pitch", "pitch target text");
                    setRealValue (processor, MySynthAudioProcessor::paramLfoTarget, 2.0f);
                    expect (target->getText (target->getValue(), 0) == "Volume", "volume target text");
                    expect (target->isAutomatable(), "target not automatable");
                }
            }
        }

        std::cout << "\nlfo triangle\n";
        std::cout << "shape phase value\n";

        const struct
        {
            double phase;
            float value;
        } shape[] = {
            { 0.0, 1.0f },
            { 0.25, 0.0f },
            { 0.5, -1.0f },
            { 0.75, 0.0f },
            { 1.0, 1.0f },
            { 1.25, 0.0f },
            { -0.25, 0.0f }
        };

        for (const auto& point : shape)
        {
            const float value = MySynthAudioProcessor::renderLfoSample (point.phase);
            std::cout << "shape " << point.phase << ' ' << value << '\n';
            expect (std::abs (value - point.value) < 1.0e-6f, "triangle shape");
        }

        // Block-end sample against a free-running triangle. A note-on in the
        // middle must not restart the phase: there is no retrigger control.
        auto trackError = [&] (float rate, float amount, int block, int blocks, int noteOnSample)
        {
            MySynthAudioProcessor processor;
            processor.setRateAndBufferSizeDetails (sampleRate, block);
            setRealValue (processor, MySynthAudioProcessor::paramOscWaveform, 0.0f);
            setRealValue (processor, MySynthAudioProcessor::paramOscLevel, 1.0f);
            setRealValue (processor, MySynthAudioProcessor::paramFilterCutoff, 20000.0f);
            setRealValue (processor, MySynthAudioProcessor::paramFilterResonance, 0.0f);
            setRealValue (processor, MySynthAudioProcessor::paramLfoRate, rate);
            setRealValue (processor, MySynthAudioProcessor::paramLfoAmount, amount);
            processor.prepareToPlay (sampleRate, block);

            juce::AudioBuffer<float> buffer (2, block);
            const double increment = (double) rate / sampleRate;
            double phase = 0.0;
            float worst = 0.0f;
            float peak = 0.0f;

            for (int b = 0; b < blocks; ++b)
            {
                juce::MidiBuffer midi;
                const int start = b * block;

                if (noteOnSample >= start && noteOnSample < start + block)
                    midi.addEvent (juce::MidiMessage::noteOn (1, 69, 1.0f), noteOnSample - start);

                processor.processBlock (buffer, midi);
                const float actual = processor.getLfoModulation();
                peak = std::max (peak, std::abs (actual));

                for (int i = 0; i < block; ++i)
                {
                    if (i == block - 1)
                        worst = std::max (worst, std::abs (actual - amount * MySynthAudioProcessor::renderLfoSample (phase)));

                    phase += increment;

                    if (phase >= 1.0)
                        phase -= std::floor (phase);
                }
            }

            std::cout << "track rate " << rate
                      << " amount " << amount
                      << " worst " << worst
                      << " peak " << peak
                      << '\n';
            return worst;
        };

        std::cout << "\nlfo generator\n";
        std::cout << "track rate amount worst peak\n";

        const float zeroDepth = trackError (9.0f, 0.0f, 128, 30, -1);
        expect (std::abs (zeroDepth) <= 0.0f, "zero depth was not exact 0");

        const float full = trackError (4.0f, 1.0f, 128, 80, -1);
        expect (full < 1.0e-4f, "full-depth triangle drifted");

        const float shallow = trackError (2.5f, MySynthAudioProcessor::lfoAmountDefault, 64, 40, -1);
        expect (shallow < 1.0e-4f, "default amount did not scale the triangle");

        const float withNote = trackError (3.0f, 1.0f, 128, 80, 5000);
        expect (withNote < 1.0e-4f, "note-on retriggered the LFO");

        std::cout << "\nlfo live amount\n";
        std::cout << "live before afterRamp laterPeak maxStep\n";

        {
            constexpr int stepBlock = 1;
            MySynthAudioProcessor processor;
            processor.setRateAndBufferSizeDetails (sampleRate, stepBlock);
            setRealValue (processor, MySynthAudioProcessor::paramLfoRate, 8.0f);
            setRealValue (processor, MySynthAudioProcessor::paramLfoAmount, 1.0f);
            processor.prepareToPlay (sampleRate, stepBlock);

            juce::AudioBuffer<float> buffer (2, stepBlock);
            juce::MidiBuffer midi;
            float before = 0.0f;

            for (int i = 0; i < 200; ++i)
            {
                processor.processBlock (buffer, midi);
                before = std::max (before, std::abs (processor.getLfoModulation()));
            }

            setRealValue (processor, MySynthAudioProcessor::paramLfoAmount, 0.0f);
            float previous = processor.getLfoModulation();
            float maxStep = 0.0f;
            constexpr int rampSamples = 2000;

            for (int i = 0; i < rampSamples; ++i)
            {
                processor.processBlock (buffer, midi);
                const float sample = processor.getLfoModulation();
                maxStep = std::max (maxStep, std::abs (sample - previous));
                previous = sample;
            }

            const float afterRamp = std::abs (processor.getLfoModulation());
            float laterPeak = afterRamp;

            for (int i = 0; i < 4000; ++i)
            {
                processor.processBlock (buffer, midi);
                laterPeak = std::max (laterPeak, std::abs (processor.getLfoModulation()));
            }

            std::cout << "live " << before
                      << ' ' << afterRamp
                      << ' ' << laterPeak
                      << ' ' << maxStep
                      << '\n';

            expect (before > 0.5f, "amount 1 did not move the LFO");
            expect (std::abs (afterRamp) <= 0.0f, "amount did not reach 0");
            expect (std::abs (laterPeak) <= 0.0f, "zero depth did not stay 0");
            expect (maxStep < 0.02f, "amount ramp stepped");
        }

        const float clampHigh = juce::jmax (21.0f, (float) (sampleRate * 0.49f));
        const float clampLow = 20.0f;

        auto diffOf = [] (const std::vector<float>& a, const std::vector<float>& b)
        {
            float diff = 0.0f;
            const size_t n = std::min (a.size(), b.size());

            for (size_t i = 0; i < n; ++i)
                diff = std::max (diff, std::abs (a[i] - b[i]));

            return diff;
        };

        auto holdNote = [&] (int target, float amount, float rate, float cutoff, float resonance,
                             int midiNote, int waveform, int totalSamples, int block)
        {
            MySynthAudioProcessor processor;
            processor.setRateAndBufferSizeDetails (sampleRate, block);
            setRealValue (processor, MySynthAudioProcessor::paramOscWaveform, (float) waveform);
            setRealValue (processor, MySynthAudioProcessor::paramOscTune, 0.0f);
            setRealValue (processor, MySynthAudioProcessor::paramOscLevel, 1.0f);
            setRealValue (processor, MySynthAudioProcessor::paramFilterCutoff, cutoff);
            setRealValue (processor, MySynthAudioProcessor::paramFilterResonance, resonance);
            setRealValue (processor, MySynthAudioProcessor::paramEnvAttack, 0.005f);
            setRealValue (processor, MySynthAudioProcessor::paramEnvDecay, 0.05f);
            setRealValue (processor, MySynthAudioProcessor::paramEnvSustain, 1.0f);
            setRealValue (processor, MySynthAudioProcessor::paramEnvRelease, 0.2f);
            setRealValue (processor, MySynthAudioProcessor::paramLfoRate, rate);
            setRealValue (processor, MySynthAudioProcessor::paramLfoAmount, amount);
            setRealValue (processor, MySynthAudioProcessor::paramLfoTarget, (float) target);
            processor.prepareToPlay (sampleRate, block);

            juce::AudioBuffer<float> buffer (2, block);
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, midiNote, 1.0f), 0);
            std::vector<float> samples;
            samples.reserve ((size_t) totalSamples);
            float minCutoff = 1.0e9f;
            float maxCutoff = 0.0f;
            float minGain = 1.0e9f;
            float maxGain = 0.0f;
            bool finite = true;
            int rendered = 0;

            while (rendered < totalSamples)
            {
                processor.processBlock (buffer, midi);
                midi.clear();

                const int count = std::min (block, totalSamples - rendered);
                const float cutoffNow = processor.getRenderedCutoffHz();
                const float gainNow = processor.getTremoloGain();
                minCutoff = std::min (minCutoff, cutoffNow);
                maxCutoff = std::max (maxCutoff, cutoffNow);
                minGain = std::min (minGain, gainNow);
                maxGain = std::max (maxGain, gainNow);

                for (int i = 0; i < count; ++i)
                {
                    const float left = buffer.getSample (0, i);
                    const float right = buffer.getSample (1, i);

                    if (! std::isfinite (left) || std::abs (left - right) > 0.0f)
                        finite = false;

                    samples.push_back (left);
                }

                rendered += block;
            }

            struct Held
            {
                std::vector<float> samples;
                float minCutoff = 0.0f;
                float maxCutoff = 0.0f;
                float minGain = 0.0f;
                float maxGain = 0.0f;
                bool finite = false;
            };

            return Held { std::move (samples), minCutoff, maxCutoff, minGain, maxGain, finite };
        };

        std::cout << "\nlfo amount 0 (bit-identical across targets)\n";
        std::cout << "amount0 pair maxDiff\n";

        {
            constexpr int samples = (int) (sampleRate * 0.25);
            const auto cutoff = holdNote (MySynthAudioProcessor::lfoTargetCutoff, 0.0f, 6.0f,
                                          1500.0f, 0.7f, 48, 1, samples, blockSize);
            const auto pitch = holdNote (MySynthAudioProcessor::lfoTargetPitch, 0.0f, 6.0f,
                                         1500.0f, 0.7f, 48, 1, samples, blockSize);
            const auto volume = holdNote (MySynthAudioProcessor::lfoTargetVolume, 0.0f, 6.0f,
                                          1500.0f, 0.7f, 48, 1, samples, blockSize);
            const float diffPitch = diffOf (cutoff.samples, pitch.samples);
            const float diffVolume = diffOf (cutoff.samples, volume.samples);

            std::cout << "amount0 pitch " << diffPitch << '\n';
            std::cout << "amount0 volume " << diffVolume << '\n';

            expect (cutoff.finite && pitch.finite && volume.finite, "amount 0 produced a non-finite sample");
            expect (std::abs (diffPitch) <= 0.0f, "amount 0 pitch was not bit-identical");
            expect (std::abs (diffVolume) <= 0.0f, "amount 0 volume was not bit-identical");
            expect (! cutoff.samples.empty()
                        && std::abs (cutoff.samples[cutoff.samples.size() / 2]) > 0.01f,
                    "amount 0 note was silent");
        }

        std::cout << "\nlfo cutoff\n";
        std::cout << "cutoff knob resonance minHz maxHz clampLow clampHigh peak\n";

        auto sweepCutoff = [&] (float knob)
        {
            constexpr float rate = 2.0f;
            const int period = (int) std::llround (sampleRate / rate) + 8;
            return holdNote (MySynthAudioProcessor::lfoTargetCutoff, 1.0f, rate,
                             knob, 1.0f, 69, 0, period, 1);
        };

        {
            const auto sweep = sweepCutoff (1000.0f);
            const float expectedMax = 1000.0f * std::exp2 (MySynthAudioProcessor::lfoCutoffOctaves);
            const float expectedMin = 1000.0f * std::exp2 (-MySynthAudioProcessor::lfoCutoffOctaves);
            float audioPeak = 0.0f;

            for (float sample : sweep.samples)
                audioPeak = std::max (audioPeak, std::abs (sample));

            std::cout << "cutoff 1000 1 " << sweep.minCutoff
                      << ' ' << sweep.maxCutoff
                      << ' ' << clampLow
                      << ' ' << clampHigh
                      << ' ' << audioPeak
                      << '\n';

            expect (sweep.finite, "cutoff sweep was not finite");
            expect (sweep.minCutoff + 1.0e-3f >= clampLow, "cutoff fell below 20 Hz");
            expect (sweep.maxCutoff <= clampHigh + 1.0e-3f, "cutoff rose above 0.49*fs");
            expect (std::abs (sweep.maxCutoff - expectedMax) / expectedMax < 0.02f, "cutoff did not reach +octaves");
            expect (std::abs (sweep.minCutoff - expectedMin) / expectedMin < 0.02f, "cutoff did not reach -octaves");
            expect (audioPeak < 2.0f, "cutoff sweep at full resonance was unstable");
        }

        {
            const auto high = sweepCutoff (18000.0f);
            const auto low = sweepCutoff (30.0f);

            std::cout << "cutoff 18000 1 " << high.minCutoff
                      << ' ' << high.maxCutoff
                      << ' ' << clampLow
                      << ' ' << clampHigh
                      << " clamp\n";
            std::cout << "cutoff 30 1 " << low.minCutoff
                      << ' ' << low.maxCutoff
                      << ' ' << clampLow
                      << ' ' << clampHigh
                      << " clamp\n";

            expect (high.finite && low.finite, "clamped cutoff sweep was not finite");
            expect (std::abs (high.maxCutoff - clampHigh) < 0.05f, "high cutoff was not clamped");
            expect (high.minCutoff + 1.0e-3f >= clampLow, "high sweep fell through the floor");
            expect (std::abs (low.minCutoff - clampLow) < 0.05f, "low cutoff was not clamped");
            expect (low.maxCutoff <= clampHigh + 1.0e-3f, "low sweep exceeded the ceiling");
        }

        std::cout << "\nlfo pitch\n";
        std::cout << "pitch measuredSemitones expectedSemitones\n";

        auto measureHz = [] (const std::vector<float>& samples, int start, int end)
        {
            double last = -1.0;
            double sum = 0.0;
            int periods = 0;

            for (int i = start + 1; i < end; ++i)
            {
                const float previous = samples[(size_t) (i - 1)];
                const float sample = samples[(size_t) i];

                if (previous <= 0.0f && sample > 0.0f)
                {
                    const float delta = sample - previous;
                    const double frac = std::abs (delta) > 0.0f ? (double) (-previous / delta) : 0.0;
                    const double cross = (double) (i - 1) + frac;

                    if (last >= 0.0)
                    {
                        sum += cross - last;
                        ++periods;
                    }

                    last = cross;
                }
            }

            return periods > 0 ? sampleRate / (sum / (double) periods) : 0.0;
        };

        {
            constexpr int start = 4000;
            constexpr int end = 12000;
            constexpr float rate = 0.1f;
            constexpr int midiNote = 69;
            const auto pitched = holdNote (MySynthAudioProcessor::lfoTargetPitch, 1.0f, rate,
                                           20000.0f, 0.0f, midiNote, 0, end, blockSize);
            const double noteHz = juce::MidiMessage::getMidiNoteInHertz (midiNote);
            const double measuredHz = measureHz (pitched.samples, start, end);
            const double measuredSemis = measuredHz > 0.0 ? 12.0 * std::log2 (measuredHz / noteHz) : -100.0;

            double expectedSum = 0.0;
            const double increment = (double) rate / sampleRate;

            for (int i = start; i < end; ++i)
            {
                const double phase = (double) i * increment;
                expectedSum += (double) MySynthAudioProcessor::renderLfoSample (phase)
                             * (double) MySynthAudioProcessor::lfoPitchSemitones;
            }

            const double expectedSemis = expectedSum / (double) (end - start);

            std::cout << "pitch " << measuredSemis << ' ' << expectedSemis << '\n';

            expect (pitched.finite, "pitch render was not finite");
            expect (std::abs (measuredSemis - expectedSemis) < 0.15, "pitch semitones");
            expect (measuredSemis > 1.0, "pitch did not move up at the triangle peak");
        }

        std::cout << "\nlfo volume\n";
        std::cout << "volume minGain maxGain ratioMin ratioMax\n";

        {
            constexpr int total = (int) (sampleRate * 0.5);
            const auto dry = holdNote (MySynthAudioProcessor::lfoTargetVolume, 0.0f, 4.0f,
                                       20000.0f, 0.0f, 69, 0, total, 1);
            const auto wet = holdNote (MySynthAudioProcessor::lfoTargetVolume, 1.0f, 4.0f,
                                       20000.0f, 0.0f, 69, 0, total, 1);
            float ratioMin = 1.0e9f;
            float ratioMax = -1.0e9f;
            int used = 0;

            for (int i = 2000; i < total; ++i)
            {
                const float base = dry.samples[(size_t) i];

                if (std::abs (base) < 0.02f)
                    continue;

                const float ratio = wet.samples[(size_t) i] / base;
                ratioMin = std::min (ratioMin, ratio);
                ratioMax = std::max (ratioMax, ratio);
                ++used;
                expect (ratio >= -1.0e-4f, "volume ratio went negative");
                expect (ratio <= 1.0f + 1.0e-4f, "volume ratio exceeded the dry sample");
            }

            std::cout << "volume " << wet.minGain
                      << ' ' << wet.maxGain
                      << ' ' << ratioMin
                      << ' ' << ratioMax
                      << '\n';

            expect (wet.finite && dry.finite, "volume render was not finite");
            expect (wet.minGain >= -1.0e-6f, "tremolo gain went negative");
            expect (wet.maxGain <= 1.0f + 1.0e-5f, "tremolo gain exceeded 1");
            expect (used > 100, "volume comparison had no loud samples");
            expect (ratioMax - ratioMin > 0.5f, "volume output did not change");
            expect (ratioMin < 0.05f, "volume did not duck");
            expect (ratioMax > 0.98f, "volume did not return to unity");
            expect (ratioMax <= 1.0f + 1.0e-4f, "volume gain exceeded 1");
        }

        std::cout << "\nlfo volume headroom (amount 1, resonance 1)\n";
        std::cout << "volumePeak waveform wetPeak dryPeak\n";

        {
            const float cutoffNote = (float) juce::MidiMessage::getMidiNoteInHertz (69);
            const int sustainSamples = (int) std::ceil (sampleRate * 1.5);
            const char* waveformNames[] = { "sine", "saw", "square", "triangle" };

            for (int waveform : { 0, 2 })
            {
                const auto dry = holdNote (MySynthAudioProcessor::lfoTargetVolume, 0.0f, 4.0f,
                                           cutoffNote, 1.0f, 69, waveform, sustainSamples, blockSize);
                const auto wet = holdNote (MySynthAudioProcessor::lfoTargetVolume, 1.0f, 4.0f,
                                           cutoffNote, 1.0f, 69, waveform, sustainSamples, blockSize);
                float dryPeak = 0.0f;
                float wetPeak = 0.0f;

                for (float sample : dry.samples)
                    dryPeak = std::max (dryPeak, std::abs (sample));

                for (float sample : wet.samples)
                    wetPeak = std::max (wetPeak, std::abs (sample));

                std::cout << "volumePeak " << waveformNames[waveform]
                          << ' ' << wetPeak
                          << ' ' << dryPeak
                          << '\n';

                expect (dry.finite && wet.finite, "volume headroom render was not finite");
                expect (wetPeak <= 1.0f, "volume peak exceeded full scale");
                expect (wetPeak <= dryPeak, "volume peak exceeded the dry peak");
            }
        }

        std::cout << "\nlfo target switch\n";
        std::cout << "switch worstStep limit\n";

        {
            constexpr float stepLimit = 0.05f;
            constexpr int block = 128;
            MySynthAudioProcessor processor;
            processor.setRateAndBufferSizeDetails (sampleRate, block);
            setRealValue (processor, MySynthAudioProcessor::paramOscWaveform, 0.0f);
            setRealValue (processor, MySynthAudioProcessor::paramOscLevel, 1.0f);
            setRealValue (processor, MySynthAudioProcessor::paramFilterCutoff, 20000.0f);
            setRealValue (processor, MySynthAudioProcessor::paramFilterResonance, 0.0f);
            setRealValue (processor, MySynthAudioProcessor::paramEnvAttack, 0.005f);
            setRealValue (processor, MySynthAudioProcessor::paramEnvDecay, 0.02f);
            setRealValue (processor, MySynthAudioProcessor::paramEnvSustain, 1.0f);
            setRealValue (processor, MySynthAudioProcessor::paramEnvRelease, 0.2f);
            setRealValue (processor, MySynthAudioProcessor::paramLfoRate, 5.0f);
            setRealValue (processor, MySynthAudioProcessor::paramLfoAmount, 1.0f);
            setRealValue (processor, MySynthAudioProcessor::paramLfoTarget,
                          (float) MySynthAudioProcessor::lfoTargetCutoff);
            processor.prepareToPlay (sampleRate, block);

            juce::AudioBuffer<float> buffer (2, block);
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, 60, 1.0f), 0);
            float previous = 0.0f;
            float worst = 0.0f;
            bool primed = false;
            const int settleBlocks = (int) std::ceil (sampleRate * 0.20 / block);
            const int holdBlocks = (int) std::ceil (sampleRate * 0.06 / block);
            const int sequence[] = {
                MySynthAudioProcessor::lfoTargetPitch,
                MySynthAudioProcessor::lfoTargetVolume,
                MySynthAudioProcessor::lfoTargetCutoff,
                MySynthAudioProcessor::lfoTargetPitch
            };

            auto take = [&] (int blocks)
            {
                for (int b = 0; b < blocks; ++b)
                {
                    processor.processBlock (buffer, midi);
                    midi.clear();

                    for (int i = 0; i < block; ++i)
                    {
                        const float sample = buffer.getSample (0, i);

                        if (primed)
                            worst = std::max (worst, std::abs (sample - previous));

                        previous = sample;
                        primed = true;
                    }
                }
            };

            take (settleBlocks);

            for (int target : sequence)
            {
                setRealValue (processor, MySynthAudioProcessor::paramLfoTarget, (float) target);
                take (holdBlocks);
            }

            const float settledCutoff = processor.getRenderedCutoffHz();

            std::cout << "switch " << worst << ' ' << stepLimit << '\n';
            std::cout << "switch settledCutoff " << settledCutoff << '\n';

            expect (std::isfinite (worst), "switch step was not finite");
            expect (worst < stepLimit, "target switch clicked");
            expect (std::abs (settledCutoff - 20000.0f) < 50.0f, "cutoff did not return after leaving that target");
        }

        std::cout << "\nlfo live rate\n";
        std::cout << "rate crossings seconds\n";

        {
            constexpr int block = 128;
            MySynthAudioProcessor processor;
            processor.setRateAndBufferSizeDetails (sampleRate, block);
            setRealValue (processor, MySynthAudioProcessor::paramLfoRate, 2.0f);
            setRealValue (processor, MySynthAudioProcessor::paramLfoAmount, 1.0f);
            processor.prepareToPlay (sampleRate, block);

            juce::AudioBuffer<float> buffer (2, block);
            juce::MidiBuffer midi;
            const int skip = (int) std::ceil (sampleRate * 0.05 / block);

            for (int i = 0; i < skip; ++i)
                processor.processBlock (buffer, midi);

            setRealValue (processor, MySynthAudioProcessor::paramLfoRate, 10.0f);

            for (int i = 0; i < skip; ++i)
                processor.processBlock (buffer, midi);

            const int countBlocks = (int) std::ceil (sampleRate * 0.50 / block);
            float previous = processor.getLfoModulation();
            int crossings = 0;

            for (int i = 0; i < countBlocks; ++i)
            {
                processor.processBlock (buffer, midi);
                const float value = processor.getLfoModulation();

                if (previous <= 0.0f && value > 0.0f)
                    ++crossings;

                previous = value;
            }

            const double seconds = (double) countBlocks * (double) block / sampleRate;
            std::cout << "rate " << crossings << ' ' << seconds << '\n';
            expect (crossings >= 4 && crossings <= 6, "automated rate was not about 10 Hz");
        }

        std::cout << "\nlfo presets\n";
        std::cout << "preset version rate amount target cutoff\n";

        MySynthAudioProcessor source;
        setRealValue (source, MySynthAudioProcessor::paramLfoRate, 8.5f);
        setRealValue (source, MySynthAudioProcessor::paramLfoAmount, 0.80f);
        setRealValue (source, MySynthAudioProcessor::paramLfoTarget,
                      (float) MySynthAudioProcessor::lfoTargetPitch);
        setRealValue (source, MySynthAudioProcessor::paramFilterCutoff, 1600.0f);

        {
            juce::MemoryBlock saved;
            source.getStateInformation (saved);
            MySynthAudioProcessor restored;
            setRealValue (restored, MySynthAudioProcessor::paramLfoRate, 1.0f);
            setRealValue (restored, MySynthAudioProcessor::paramLfoAmount, 0.10f);
            setRealValue (restored, MySynthAudioProcessor::paramLfoTarget,
                          (float) MySynthAudioProcessor::lfoTargetVolume);
            restored.setStateInformation (saved.getData(), (int) saved.getSize());

            const float rate = rawParam (restored, MySynthAudioProcessor::paramLfoRate);
            const float amount = rawParam (restored, MySynthAudioProcessor::paramLfoAmount);
            const float target = rawParam (restored, MySynthAudioProcessor::paramLfoTarget);
            const float cutoff = rawParam (restored, MySynthAudioProcessor::paramFilterCutoff);
            std::cout << "preset 5 " << rate << ' ' << amount << ' ' << target << ' ' << cutoff << '\n';

            expect (nearValue (rate, 8.5f), "v5 rate was not restored");
            expect (nearValue (amount, 0.80f), "v5 amount was not restored");
            expect (nearValue (target, (float) MySynthAudioProcessor::lfoTargetPitch), "v5 target was not restored");
            expect (nearValue (cutoff, 1600.0f), "v5 cutoff was not restored");
            expect ((int) restored.getAPVTS().state.getProperty ("stateVersion")
                        == MySynthAudioProcessor::stateVersion,
                    "v5 stateVersion");
        }

        auto loadVersion = [&] (int version, bool stripAllLfoKeys)
        {
            auto xml = source.getAPVTS().copyState().createXml();
            expect (xml != nullptr, "lfo state xml missing");

            if (xml == nullptr)
                return;

            for (int i = xml->getNumChildElements(); --i >= 0;)
            {
                auto* child = xml->getChildElement (i);

                if (child == nullptr)
                    continue;

                const auto id = child->getStringAttribute ("id");
                const bool drop = stripAllLfoKeys ? id.startsWith ("lfo") : id == "lfoTarget";

                if (drop)
                    xml->removeChildElement (child, true);
            }

            xml->setAttribute ("stateVersion", version);

            juce::MemoryBlock legacy;
            StateWriter {}.write (*xml, legacy);

            MySynthAudioProcessor oldPreset;
            setRealValue (oldPreset, MySynthAudioProcessor::paramLfoRate, 12.0f);
            setRealValue (oldPreset, MySynthAudioProcessor::paramLfoAmount, 0.90f);
            setRealValue (oldPreset, MySynthAudioProcessor::paramLfoTarget,
                          (float) MySynthAudioProcessor::lfoTargetVolume);
            setRealValue (oldPreset, MySynthAudioProcessor::paramFilterCutoff, 400.0f);
            oldPreset.setStateInformation (legacy.getData(), (int) legacy.getSize());

            const float rate = rawParam (oldPreset, MySynthAudioProcessor::paramLfoRate);
            const float amount = rawParam (oldPreset, MySynthAudioProcessor::paramLfoAmount);
            const float target = rawParam (oldPreset, MySynthAudioProcessor::paramLfoTarget);
            const float cutoff = rawParam (oldPreset, MySynthAudioProcessor::paramFilterCutoff);
            std::cout << "preset " << version
                      << ' ' << rate
                      << ' ' << amount
                      << ' ' << target
                      << ' ' << cutoff
                      << '\n';

            expect (nearValue (target, (float) MySynthAudioProcessor::lfoTargetCutoff), "legacy target was not Cutoff");
            expect (nearValue (cutoff, 1600.0f), "legacy preset changed cutoff");
            expect ((int) oldPreset.getAPVTS().state.getProperty ("stateVersion")
                        == MySynthAudioProcessor::stateVersion,
                    "legacy stateVersion was not migrated");

            if (stripAllLfoKeys)
            {
                expect (nearValue (rate, MySynthAudioProcessor::lfoRateDefaultHz), "legacy rate default");
                expect (nearValue (amount, MySynthAudioProcessor::lfoAmountDefault), "legacy amount default");
            }
            else
            {
                expect (nearValue (rate, 8.5f), "v4 rate was reset");
                expect (nearValue (amount, 0.80f), "v4 amount was reset");
            }
        };

        loadVersion (4, false);
        loadVersion (3, true);

        return failed;
    }
}

int main()
{
    const char* names[] = { "sine", "saw", "square", "triangle" };
    const int notes[] = { 36, 48, 60, 69, 81 };
    const bool oscillatorsFailed = oscillatorCheckFailed();
    const bool bypassFailed = bypassCheckFailed();
    const bool envelopeFailed = envelopeCheckFailed();
    const bool lfoFailed = lfoCheckFailed();
    bool failed = oscillatorsFailed || bypassFailed || envelopeFailed || lfoFailed;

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

            // All Sound Off is still an instant cut. All Notes Off now releases,
            // so the old silence check on that tail would reject a working envelope.
            if (stats.sustainPeak > 1.0f
                || stats.tailAfterSoundOff > 1.0e-5f
                || notesOffTail < 0.02f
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
