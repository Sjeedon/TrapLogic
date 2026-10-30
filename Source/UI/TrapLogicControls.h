#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "NeoHelpers.h"

//==============================================================================
class NeoPanel : public juce::Component
{
public:
    NeoPanel (juce::String titleToUse, juce::Colour accentToUse);

    void paint (juce::Graphics& g) override;

    juce::Rectangle<int> getContentBounds() const;
    juce::Colour getAccent() const { return accent; }

private:
    juce::String title;
    juce::Colour accent;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NeoPanel)
};

//==============================================================================
class NeoKnob : public juce::Component
{
public:
    enum class SizeHint { Secondary, Primary };
    enum class Mapping { Linear, Logarithmic };

    // Envelope times are stored in seconds. Under 100 ms the readout switches
    // to milliseconds so 1 ms does not draw as "0.00 s".
    enum class Readout { Standard, EnvelopeSeconds };

    NeoKnob (juce::String labelToUse,
             juce::Colour accentToUse,
             double minValue = 0.0,
             double maxValue = 1.0,
             double initialValue = 0.5,
             juce::String valueSuffix = {},
             SizeHint sizeHint = SizeHint::Secondary,
             Mapping mapping = Mapping::Linear,
             Readout readout = Readout::Standard);

    // Shared with the host parameter text so the knob and the host match.
    static juce::String formatEnvelopeSeconds (double seconds);
    static float parseEnvelopeSeconds (const juce::String& text);

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

    double getValue() const { return value; }
    double getMinimum() const { return minimum; }
    double getMaximum() const { return maximum; }
    void setValue (double newValue, bool sendNotification = true);

    std::function<void()> onDragStart;
    std::function<void (double)> onValueChange;
    std::function<void()> onDragEnd;

private:
    void updateFromDrag (const juce::MouseEvent& e);
    float getNormalised() const;
    double normalisedFromValue (double v) const;
    double valueFromNormalised (double proportion) const;
    juce::String formatValue() const;

    juce::String label;
    juce::Colour accent;
    juce::String suffix;
    SizeHint sizeHint = SizeHint::Secondary;
    Mapping mapping = Mapping::Linear;
    Readout readout = Readout::Standard;
    double minimum = 0.0;
    double maximum = 1.0;
    double value = 0.5;
    double dragStartNormalised = 0.5;
    int dragStartY = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NeoKnob)
};

//==============================================================================
class NeoSelector : public juce::Component
{
public:
    NeoSelector (juce::StringArray optionsToUse, juce::Colour accentToUse, int initialIndex = 0);

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;

    int getSelectedIndex() const { return selected; }
    juce::String getSelectedText() const;
    void setSelectedIndex (int newIndex, bool sendNotification = true);

    std::function<void (int)> onSelectionChanged;

private:
    juce::StringArray options;
    juce::Colour accent;
    int selected = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NeoSelector)
};

//==============================================================================
class OledDisplay : public juce::Component
{
public:
    enum class Mode { Waveform, Filter, Envelope, Lfo, Effects, Output };

    OledDisplay (Mode modeToUse, juce::Colour accentToUse);

    void paint (juce::Graphics& g) override;
    void setCaption (juce::String newCaption);
    void setSecondaryText (juce::String newText);
    void setWaveformIndex (int newIndex);

    // Real parameter values for the live filter and envelope traces.
    // Call from the message thread. Repaints only when a value changes.
    void setFilterResponse (float cutoffHz, float resonance, double sampleRate);
    void setEnvelopeShape (float attackSeconds,
                           float decaySeconds,
                           float sustainLevel,
                           float releaseSeconds);

    // Rate and amount for the existing triangle trace. Message thread only.
    // Defaults match the LFO knobs, so the first paint is the original trace.
    void setLfoShape (float rateHz, float amount);

private:
    void paintWaveform (juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintFilter (juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintEnvelope (juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintLfo (juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintEffects (juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintOutput (juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintGrid (juce::Graphics& g, juce::Rectangle<float> area) const;
    static float waveformValue (int waveformIndex, float phase01);

    Mode mode;
    juce::Colour accent;
    juce::String caption;
    juce::String secondary;
    int waveformIndex = 0;

    // Defaults match the parameter defaults so the first paint is already in range.
    float filterCutoffHz = 8000.0f;
    float filterResonance = 0.2f;
    double filterSampleRate = 44100.0;
    float envAttackSeconds = 0.005f;
    float envDecaySeconds = 0.250f;
    float envSustainLevel = 0.700f;
    float envReleaseSeconds = 0.350f;
    float lfoRateHz = 2.5f;
    float lfoAmount = 0.35f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OledDisplay)
};

//==============================================================================
class OutputMeter : public juce::Component
{
public:
    OutputMeter() = default;

    void paint (juce::Graphics& g) override;
    void setLevel (float newLevel);

private:
    float level = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OutputMeter)
};
