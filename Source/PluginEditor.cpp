#include "PluginEditor.h"

#include <cmath>

namespace
{
    constexpr int kWindowWidth = 1180;
    constexpr int kWindowHeight = 700;
    constexpr int kHeaderHeight = 58;
    constexpr int kIndexHeight = 44;
    constexpr int kFooterHeight = 40;
}

MySynthAudioProcessorEditor::MySynthAudioProcessorEditor (MySynthAudioProcessor& p)
    : AudioProcessorEditor (&p),
      audioProcessor (p)
{
    setSize (kWindowWidth, kWindowHeight);
    setResizable (false, false);

    oscDisplay.setCaption ("OSC");
    filterDisplay.setCaption ("FILTER");
    filterDisplay.setSecondaryText ("LP");
    envDisplay.setCaption ("ENV");
    envDisplay.setSecondaryText ("LIVE");
    modDisplay.setCaption ("LFO");
    modDisplay.setSecondaryText ("TRI");
    fxDisplay.setCaption ("FX");
    fxDisplay.setSecondaryText ("PREVIEW");
    outDisplay.setCaption ("OUT");
    outDisplay.setSecondaryText ("LEVEL");

    addAndMakeVisible (oscPanel);
    addAndMakeVisible (filterPanel);
    addAndMakeVisible (envPanel);
    addAndMakeVisible (modPanel);
    addAndMakeVisible (fxPanel);
    addAndMakeVisible (outPanel);

    addAndMakeVisible (oscDisplay);
    addAndMakeVisible (filterDisplay);
    addAndMakeVisible (envDisplay);
    addAndMakeVisible (modDisplay);
    addAndMakeVisible (fxDisplay);
    addAndMakeVisible (outDisplay);

    addAndMakeVisible (waveSelector);
    addAndMakeVisible (oscTune);
    addAndMakeVisible (oscLevel);

    addAndMakeVisible (filterType);
    addAndMakeVisible (cutoff);
    addAndMakeVisible (resonance);

    addAndMakeVisible (attack);
    addAndMakeVisible (decay);
    addAndMakeVisible (sustain);
    addAndMakeVisible (release);

    addAndMakeVisible (lfoTarget);
    addAndMakeVisible (lfoRate);
    addAndMakeVisible (lfoAmount);

    addAndMakeVisible (reverb);
    addAndMakeVisible (delay);

    addAndMakeVisible (master);
    addAndMakeVisible (outputMeter);

    // Preview-only modules: visible but not interactive (QA: no fake functionality).
    // Cutoff, resonance, the amplitude envelope, and the LFO controls are live.
    // The LP/BP/HP selector stays locked because only the low-pass is implemented.
    // Reverb, delay, and master stay locked; those sections are separate work.
    auto lockPreview = [] (juce::Component& c)
    {
        c.setInterceptsMouseClicks (false, false);
        c.setAlpha (0.48f);
    };

    lockPreview (filterType);
    lockPreview (reverb);
    lockPreview (delay);
    lockPreview (master);

    setupOscillatorAttachments();
    setupFilterAttachments();
    setupEnvelopeAttachments();
    setupLfoAttachments();
    startTimerHz (30);
}

MySynthAudioProcessorEditor::~MySynthAudioProcessorEditor()
{
    stopTimer();
    waveAttachment.reset();
    tuneAttachment.reset();
    levelAttachment.reset();
    cutoffAttachment.reset();
    resonanceAttachment.reset();
    attackAttachment.reset();
    decayAttachment.reset();
    sustainAttachment.reset();
    releaseAttachment.reset();
    lfoTargetAttachment.reset();
    lfoRateAttachment.reset();
    lfoAmountAttachment.reset();
}

void MySynthAudioProcessorEditor::updateOscDisplay (int waveformIndex)
{
    static const char* names[] = { "SINE", "SAW", "SQUARE", "TRI" };
    const int safe = juce::jlimit (0, 3, waveformIndex);
    oscDisplay.setCaption (names[safe]);
    oscDisplay.setSecondaryText ("LIVE");
    oscDisplay.setWaveformIndex (safe);
}

void MySynthAudioProcessorEditor::setupOscillatorAttachments()
{
    auto& apvts = audioProcessor.getAPVTS();

    auto* waveParam = dynamic_cast<juce::RangedAudioParameter*> (
        apvts.getParameter (MySynthAudioProcessor::paramOscWaveform));
    auto* tuneParam = dynamic_cast<juce::RangedAudioParameter*> (
        apvts.getParameter (MySynthAudioProcessor::paramOscTune));
    auto* levelParam = dynamic_cast<juce::RangedAudioParameter*> (
        apvts.getParameter (MySynthAudioProcessor::paramOscLevel));

    jassert (waveParam != nullptr && tuneParam != nullptr && levelParam != nullptr);

    waveAttachment = std::make_unique<juce::ParameterAttachment> (
        *waveParam,
        [this] (float newValue)
        {
            const int index = juce::jlimit (0, 3, (int) std::lround (newValue));
            waveSelector.setSelectedIndex (index, false);
            updateOscDisplay (index);
        },
        nullptr);

    waveSelector.onSelectionChanged = [this] (int index)
    {
        if (waveAttachment != nullptr)
            waveAttachment->setValueAsCompleteGesture ((float) index);
    };

    tuneAttachment = std::make_unique<juce::ParameterAttachment> (
        *tuneParam,
        [this] (float newValue)
        {
            oscTune.setValue ((double) newValue, false);
        },
        nullptr);

    oscTune.onDragStart = [this]
    {
        if (tuneAttachment != nullptr)
            tuneAttachment->beginGesture();
    };

    oscTune.onValueChange = [this] (double newValue)
    {
        if (tuneAttachment != nullptr)
            tuneAttachment->setValueAsPartOfGesture ((float) newValue);
    };

    oscTune.onDragEnd = [this]
    {
        if (tuneAttachment != nullptr)
            tuneAttachment->endGesture();
    };

    levelAttachment = std::make_unique<juce::ParameterAttachment> (
        *levelParam,
        [this] (float newValue)
        {
            oscLevel.setValue ((double) newValue, false);
        },
        nullptr);

    oscLevel.onDragStart = [this]
    {
        if (levelAttachment != nullptr)
            levelAttachment->beginGesture();
    };

    oscLevel.onValueChange = [this] (double newValue)
    {
        if (levelAttachment != nullptr)
            levelAttachment->setValueAsPartOfGesture ((float) newValue);
    };

    oscLevel.onDragEnd = [this]
    {
        if (levelAttachment != nullptr)
            levelAttachment->endGesture();
    };

    // Push current host/parameter state into the controls.
    waveAttachment->sendInitialUpdate();
    tuneAttachment->sendInitialUpdate();
    levelAttachment->sendInitialUpdate();
}

void MySynthAudioProcessorEditor::setupFilterAttachments()
{
    auto& apvts = audioProcessor.getAPVTS();

    auto* cutoffParam = dynamic_cast<juce::RangedAudioParameter*> (
        apvts.getParameter (MySynthAudioProcessor::paramFilterCutoff));
    auto* resonanceParam = dynamic_cast<juce::RangedAudioParameter*> (
        apvts.getParameter (MySynthAudioProcessor::paramFilterResonance));

    jassert (cutoffParam != nullptr && resonanceParam != nullptr);

    cutoffAttachment = std::make_unique<juce::ParameterAttachment> (
        *cutoffParam,
        [this] (float newValue)
        {
            cutoff.setValue ((double) newValue, false);
            updateFilterDisplay();
        },
        nullptr);

    cutoff.onDragStart = [this]
    {
        if (cutoffAttachment != nullptr)
            cutoffAttachment->beginGesture();
    };

    cutoff.onValueChange = [this] (double newValue)
    {
        if (cutoffAttachment != nullptr)
            cutoffAttachment->setValueAsPartOfGesture ((float) newValue);
    };

    cutoff.onDragEnd = [this]
    {
        if (cutoffAttachment != nullptr)
            cutoffAttachment->endGesture();
    };

    resonanceAttachment = std::make_unique<juce::ParameterAttachment> (
        *resonanceParam,
        [this] (float newValue)
        {
            resonance.setValue ((double) newValue, false);
            updateFilterDisplay();
        },
        nullptr);

    resonance.onDragStart = [this]
    {
        if (resonanceAttachment != nullptr)
            resonanceAttachment->beginGesture();
    };

    resonance.onValueChange = [this] (double newValue)
    {
        if (resonanceAttachment != nullptr)
            resonanceAttachment->setValueAsPartOfGesture ((float) newValue);
    };

    resonance.onDragEnd = [this]
    {
        if (resonanceAttachment != nullptr)
            resonanceAttachment->endGesture();
    };

    cutoffAttachment->sendInitialUpdate();
    resonanceAttachment->sendInitialUpdate();
}

void MySynthAudioProcessorEditor::attachKnob (juce::RangedAudioParameter& parameter,
                                              NeoKnob& knob,
                                              std::unique_ptr<juce::ParameterAttachment>& attachment)
{
    attachment = std::make_unique<juce::ParameterAttachment> (
        parameter,
        [this, &knob] (float newValue)
        {
            knob.setValue ((double) newValue, false);
            updateEnvelopeDisplay();
        },
        nullptr);

    knob.onDragStart = [&attachment]
    {
        if (attachment != nullptr)
            attachment->beginGesture();
    };

    knob.onValueChange = [&attachment] (double newValue)
    {
        if (attachment != nullptr)
            attachment->setValueAsPartOfGesture ((float) newValue);
    };

    knob.onDragEnd = [&attachment]
    {
        if (attachment != nullptr)
            attachment->endGesture();
    };

    attachment->sendInitialUpdate();
}

void MySynthAudioProcessorEditor::setupEnvelopeAttachments()
{
    auto& apvts = audioProcessor.getAPVTS();

    auto* attackParam = dynamic_cast<juce::RangedAudioParameter*> (
        apvts.getParameter (MySynthAudioProcessor::paramEnvAttack));
    auto* decayParam = dynamic_cast<juce::RangedAudioParameter*> (
        apvts.getParameter (MySynthAudioProcessor::paramEnvDecay));
    auto* sustainParam = dynamic_cast<juce::RangedAudioParameter*> (
        apvts.getParameter (MySynthAudioProcessor::paramEnvSustain));
    auto* releaseParam = dynamic_cast<juce::RangedAudioParameter*> (
        apvts.getParameter (MySynthAudioProcessor::paramEnvRelease));

    jassert (attackParam != nullptr && decayParam != nullptr
             && sustainParam != nullptr && releaseParam != nullptr);

    if (attackParam == nullptr || decayParam == nullptr
        || sustainParam == nullptr || releaseParam == nullptr)
        return;

    attachKnob (*attackParam, attack, attackAttachment);
    attachKnob (*decayParam, decay, decayAttachment);
    attachKnob (*sustainParam, sustain, sustainAttachment);
    attachKnob (*releaseParam, release, releaseAttachment);
}

void MySynthAudioProcessorEditor::updateLfoDisplay()
{
    modDisplay.setLfoShape ((float) lfoRate.getValue(), (float) lfoAmount.getValue());
}

void MySynthAudioProcessorEditor::setupLfoAttachments()
{
    auto& apvts = audioProcessor.getAPVTS();

    auto* rateParam = dynamic_cast<juce::RangedAudioParameter*> (
        apvts.getParameter (MySynthAudioProcessor::paramLfoRate));
    auto* amountParam = dynamic_cast<juce::RangedAudioParameter*> (
        apvts.getParameter (MySynthAudioProcessor::paramLfoAmount));

    jassert (rateParam != nullptr && amountParam != nullptr);

    if (rateParam == nullptr || amountParam == nullptr)
        return;

    auto* targetParam = dynamic_cast<juce::RangedAudioParameter*> (
        apvts.getParameter (MySynthAudioProcessor::paramLfoTarget));

    jassert (targetParam != nullptr);

    if (targetParam != nullptr)
    {
        lfoTargetAttachment = std::make_unique<juce::ParameterAttachment> (
            *targetParam,
            [this] (float newValue)
            {
                lfoTarget.setSelectedIndex (juce::jlimit (0, 2, (int) std::lround (newValue)), false);
            },
            nullptr);

        lfoTarget.onSelectionChanged = [this] (int index)
        {
            if (lfoTargetAttachment != nullptr)
                lfoTargetAttachment->setValueAsCompleteGesture ((float) index);
        };

        lfoTargetAttachment->sendInitialUpdate();
    }

    auto bind = [this] (juce::RangedAudioParameter& parameter,
                        NeoKnob& knob,
                        std::unique_ptr<juce::ParameterAttachment>& attachment)
    {
        attachment = std::make_unique<juce::ParameterAttachment> (
            parameter,
            [this, &knob] (float newValue)
            {
                knob.setValue ((double) newValue, false);
                updateLfoDisplay();
            },
            nullptr);

        knob.onDragStart = [&attachment]
        {
            if (attachment != nullptr)
                attachment->beginGesture();
        };

        knob.onValueChange = [&attachment] (double newValue)
        {
            if (attachment != nullptr)
                attachment->setValueAsPartOfGesture ((float) newValue);
        };

        knob.onDragEnd = [&attachment]
        {
            if (attachment != nullptr)
                attachment->endGesture();
        };

        attachment->sendInitialUpdate();
    };

    bind (*rateParam, lfoRate, lfoRateAttachment);
    bind (*amountParam, lfoAmount, lfoAmountAttachment);
}

void MySynthAudioProcessorEditor::timerCallback()
{
    const float peak = audioProcessor.getOutputPeak();

    // Panic stores an exact 0. Snap the ballistics instead of coasting on the 0.92 decay.
    if (peak <= 1.0e-6f)
        displayedMeterLevel = 0.0f;
    else
        displayedMeterLevel += (peak - displayedMeterLevel) * 0.35f;

    outputMeter.setLevel (juce::jlimit (0.0f, 1.0f, displayedMeterLevel / 0.2f));

    // Sample rate is not a parameter. The filter trace depends on it through
    // the bilinear warp, so pick it up here when the host changes it.
    const double reportedRate = audioProcessor.getSampleRate();
    const double safeRate = (reportedRate >= 8000.0 && reportedRate <= 768000.0)
                                ? reportedRate
                                : 44100.0;

    if (std::abs (safeRate - displayedFilterSampleRate) >= 0.5)
    {
        displayedFilterSampleRate = safeRate;
        updateFilterDisplay();
    }
}

void MySynthAudioProcessorEditor::updateFilterDisplay()
{
    const double reportedRate = audioProcessor.getSampleRate();
    const double safeRate = (reportedRate >= 8000.0 && reportedRate <= 768000.0)
                                ? reportedRate
                                : 44100.0;

    filterDisplay.setFilterResponse ((float) cutoff.getValue(),
                                     (float) resonance.getValue(),
                                     safeRate);
}

void MySynthAudioProcessorEditor::updateEnvelopeDisplay()
{
    envDisplay.setEnvelopeShape ((float) attack.getValue(),
                                 (float) decay.getValue(),
                                 (float) sustain.getValue(),
                                 (float) release.getValue());
}

void MySynthAudioProcessorEditor::paint (juce::Graphics& g)
{
    NeoHelpers::paintChassis (g, getLocalBounds().toFloat());

    auto area = getLocalBounds();
    auto header = area.removeFromTop (kHeaderHeight);
    auto index = area.removeFromTop (kIndexHeight);
    auto footer = area.removeFromBottom (kFooterHeight);

    paintHeader (g, header);
    paintSectionIndex (g, index);

    // Footer well
    {
        auto well = footer.reduced (16, 8).toFloat();
        NeoHelpers::paintOledWell (g, well, 8.0f);
        g.setColour (TrapLogicColours::oledDim());
        g.setFont (NeoHelpers::oledFont (10.0f));
        g.drawText ("TrapLogic  ·  oscillator, low-pass and envelope live  ·  dimmed modules are preview-only",
                    well.reduced (14.0f, 0.0f).toNearestInt(),
                    juce::Justification::centredLeft,
                    false);
    }
}

void MySynthAudioProcessorEditor::paintHeader (juce::Graphics& g, juce::Rectangle<int> area) const
{
    auto shell = area.reduced (14, 8).toFloat();
    NeoHelpers::paintOledWell (g, shell, 10.0f);

    auto bounds = shell.reduced (16.0f, 10.0f);

    // Brand mark
    g.setColour (TrapLogicColours::accent());
    g.fillRoundedRectangle (bounds.getX(), bounds.getCentreY() - 6.0f, 3.0f, 12.0f, 1.2f);

    g.setColour (TrapLogicColours::oledText());
    g.setFont (NeoHelpers::brandFont (20.0f));
    g.drawText ("TrapLogic",
                bounds.withTrimmedLeft (12.0f).removeFromLeft (130.0f).toNearestInt(),
                juce::Justification::centredLeft,
                false);

    // Preset capsule
    auto preset = juce::Rectangle<float> (300.0f, 28.0f).withCentre (bounds.getCentre());
    g.setColour (TrapLogicColours::oledPanel());
    g.fillRoundedRectangle (preset, 8.0f);
    g.setColour (juce::Colours::white.withAlpha (0.06f));
    g.drawRoundedRectangle (preset, 8.0f, 1.0f);
    g.setColour (TrapLogicColours::oledText());
    g.setFont (NeoHelpers::oledFont (12.0f));
    g.drawText ("Default Preset", preset.toNearestInt(), juce::Justification::centred, false);

    // Nav placeholders. Same inactive treatment as the preview-only controls,
    // which call setAlpha (0.48f). Painted glyphs have no component, so the
    // alpha is applied to this layer. They stay non-clickable.
    auto drawNav = [&g] (juce::Rectangle<float> r, const char* glyph)
    {
        g.setColour (TrapLogicColours::oledPanel());
        g.fillRoundedRectangle (r, 7.0f);
        g.setColour (TrapLogicColours::oledText().withAlpha (0.85f));
        g.setFont (NeoHelpers::sectionFont (13.0f));
        g.drawText (glyph, r.toNearestInt(), juce::Justification::centred, false);
    };

    g.beginTransparencyLayer (0.48f);
    drawNav ({ bounds.getRight() - 78.0f, bounds.getCentreY() - 12.0f, 28.0f, 24.0f }, "<");
    drawNav ({ bounds.getRight() - 42.0f, bounds.getCentreY() - 12.0f, 28.0f, 24.0f }, ">");
    g.endTransparencyLayer();
}

void MySynthAudioProcessorEditor::paintSectionIndex (juce::Graphics& g, juce::Rectangle<int> area) const
{
    struct Item { const char* name; juce::Colour colour; };
    const Item items[] = {
        { "OSC",    TrapLogicColours::sectionOsc() },
        { "FILTER", TrapLogicColours::sectionFilter() },
        { "ENV",    TrapLogicColours::sectionEnv() },
        { "LFO",    TrapLogicColours::sectionMod() },
        { "FX",     TrapLogicColours::sectionFx() },
        { "MASTER", TrapLogicColours::sectionOut() },
    };

    auto strip = area.reduced (18, 8).toFloat();
    NeoHelpers::paintRecessedSurface (g, strip, 10.0f, TrapLogicColours::chassisDeep());

    const float cellW = strip.getWidth() / 6.0f;

    for (int i = 0; i < 6; ++i)
    {
        auto cell = strip.withWidth (cellW).withX (strip.getX() + cellW * (float) i);

        g.setColour (items[i].colour);
        g.fillEllipse (cell.getCentreX() - 3.0f, cell.getY() + 8.0f, 6.0f, 6.0f);

        g.setColour (TrapLogicColours::textSecondary());
        g.setFont (NeoHelpers::labelFont (10.0f));
        g.drawText (items[i].name,
                    cell.withTrimmedTop (16.0f).toNearestInt(),
                    juce::Justification::centred,
                    false);
    }
}

void MySynthAudioProcessorEditor::resized()
{
    auto area = getLocalBounds();
    area.removeFromTop (kHeaderHeight + kIndexHeight);
    area.removeFromBottom (kFooterHeight);
    area.reduce (16, 10);

    // Proportional module widths: ENV needs more room for ADSR; MASTER slightly wider
    const float weights[6] = { 1.05f, 1.05f, 1.25f, 0.95f, 0.95f, 1.15f };
    float weightSum = 0.0f;
    for (auto w : weights) weightSum += w;

    const int gap = 12;
    const int totalGaps = gap * 5;
    const int usable = area.getWidth() - totalGaps;

    NeoPanel* panels[6] = { &oscPanel, &filterPanel, &envPanel, &modPanel, &fxPanel, &outPanel };
    juce::Rectangle<int> contents[6];

    int x = area.getX();
    for (int i = 0; i < 6; ++i)
    {
        const int w = (i == 5)
                        ? (area.getRight() - x)
                        : juce::roundToInt ((float) usable * (weights[i] / weightSum));
        auto r = juce::Rectangle<int> (x, area.getY(), w, area.getHeight());
        panels[i]->setBounds (r);
        contents[i] = panels[i]->getContentBounds() + r.getPosition();
        x += w + gap;
    }

    auto layoutPair = [] (juce::Rectangle<int> knobs, juce::Component& a, juce::Component& b)
    {
        const int half = knobs.getWidth() / 2;
        a.setBounds (knobs.removeFromLeft (half).reduced (3));
        b.setBounds (knobs.reduced (3));
    };

    // Oscillator
    {
        auto c = contents[0];
        oscDisplay.setBounds (c.removeFromTop (86).reduced (1, 0));
        c.removeFromTop (10);
        waveSelector.setBounds (c.removeFromTop (30).reduced (1, 0));
        c.removeFromTop (8);
        layoutPair (c, oscTune, oscLevel);
    }

    // Filter
    {
        auto c = contents[1];
        filterDisplay.setBounds (c.removeFromTop (86).reduced (1, 0));
        c.removeFromTop (10);
        filterType.setBounds (c.removeFromTop (30).reduced (1, 0));
        c.removeFromTop (8);
        layoutPair (c, cutoff, resonance);
    }

    // Envelope
    {
        auto c = contents[2];
        envDisplay.setBounds (c.removeFromTop (86).reduced (1, 0));
        c.removeFromTop (10);
        const int w = c.getWidth() / 4;
        attack.setBounds (c.removeFromLeft (w).reduced (2));
        decay.setBounds (c.removeFromLeft (w).reduced (2));
        sustain.setBounds (c.removeFromLeft (w).reduced (2));
        release.setBounds (c.reduced (2));
    }

    // LFO
    {
        auto c = contents[3];
        modDisplay.setBounds (c.removeFromTop (86).reduced (1, 0));
        c.removeFromTop (10);
        lfoTarget.setBounds (c.removeFromTop (30).reduced (1, 0));
        c.removeFromTop (8);
        layoutPair (c, lfoRate, lfoAmount);
    }

    // Effects
    {
        auto c = contents[4];
        fxDisplay.setBounds (c.removeFromTop (86).reduced (1, 0));
        c.removeFromTop (10);
        layoutPair (c, reverb, delay);
    }

    // Master
    {
        auto c = contents[5];
        outDisplay.setBounds (c.removeFromTop (86).reduced (1, 0));
        c.removeFromTop (8);
        master.setBounds (c.removeFromTop (c.getHeight() - 44).reduced (6, 0));
        outputMeter.setBounds (c.reduced (1, 0));
    }
}
