#include "TrapLogicControls.h"

#include <cmath>

namespace
{
    constexpr float kStartAngle = juce::MathConstants<float>::pi * 1.25f;
    constexpr float kEndAngle   = juce::MathConstants<float>::pi * 2.75f;
    constexpr float kAngleRange = kEndAngle - kStartAngle;
}

//==============================================================================
NeoPanel::NeoPanel (juce::String titleToUse, juce::Colour accentToUse)
    : title (std::move (titleToUse)),
      accent (accentToUse)
{
    setInterceptsMouseClicks (false, false);
}

void NeoPanel::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced (1.5f);
    NeoHelpers::paintRaisedSurface (g, bounds, 14.0f, 1.0f);

    auto header = juce::Rectangle<float> (bounds.getX() + 14.0f,
                                          bounds.getY() + 11.0f,
                                          bounds.getWidth() - 28.0f,
                                          16.0f);

    g.setColour (accent.withAlpha (0.9f));
    g.fillRoundedRectangle (header.getX(), header.getCentreY() - 3.5f, 3.0f, 7.0f, 1.2f);

    g.setColour (TrapLogicColours::textSecondary());
    g.setFont (NeoHelpers::sectionFont (11.0f));
    g.drawText (title,
                header.withTrimmedLeft (10.0f).toNearestInt(),
                juce::Justification::centredLeft,
                false);
}

juce::Rectangle<int> NeoPanel::getContentBounds() const
{
    return getLocalBounds().reduced (14, 12).withTrimmedTop (30);
}

//==============================================================================
NeoKnob::NeoKnob (juce::String labelToUse,
                  juce::Colour accentToUse,
                  double minValue,
                  double maxValue,
                  double initialValue,
                  juce::String valueSuffix,
                  SizeHint hint,
                  Mapping mappingToUse,
                  Readout readoutToUse)
    : label (std::move (labelToUse)),
      accent (accentToUse),
      suffix (std::move (valueSuffix)),
      sizeHint (hint),
      mapping (mappingToUse),
      readout (readoutToUse),
      minimum (minValue),
      maximum (maxValue),
      value (juce::jlimit (minValue, maxValue, initialValue))
{
}

juce::String NeoKnob::formatEnvelopeSeconds (double seconds)
{
    // Two-decimal seconds hide the bottom of the 1 ms–5 s range.
    constexpr double millisecondCutoff = 0.1;

    if (seconds < millisecondCutoff)
    {
        auto text = juce::String (seconds * 1000.0, 1);

        if (text.endsWith (".0"))
            text = text.dropLastCharacters (2);

        return text + " ms";
    }

    return juce::String (seconds, 2) + " s";
}

float NeoKnob::parseEnvelopeSeconds (const juce::String& text)
{
    const auto trimmed = text.trim();
    const float number = trimmed.getFloatValue();

    // "ms" has to win over a trailing "s", or "5 ms" parses as 5 seconds.
    if (trimmed.containsIgnoreCase ("ms"))
        return number * 0.001f;

    return number;
}

float NeoKnob::getNormalised() const
{
    return (float) normalisedFromValue (value);
}

double NeoKnob::normalisedFromValue (double v) const
{
    v = juce::jlimit (minimum, maximum, v);

    if (maximum <= minimum)
        return 0.0;

    if (mapping == Mapping::Logarithmic && minimum > 0.0 && v > 0.0)
        return std::log (v / minimum) / std::log (maximum / minimum);

    return (v - minimum) / (maximum - minimum);
}

double NeoKnob::valueFromNormalised (double proportion) const
{
    proportion = juce::jlimit (0.0, 1.0, proportion);

    if (mapping == Mapping::Logarithmic && minimum > 0.0 && maximum > minimum)
        return minimum * std::pow (maximum / minimum, proportion);

    return minimum + (maximum - minimum) * proportion;
}

juce::String NeoKnob::formatValue() const
{
    if (readout == Readout::EnvelopeSeconds)
        return formatEnvelopeSeconds (value);

    juce::String valueText;

    if (maximum - minimum >= 50.0)
        valueText = juce::String (value, 0);
    else if (maximum - minimum >= 5.0)
        valueText = juce::String (value, 1);
    else
        valueText = juce::String (value, 2);

    if (suffix.isNotEmpty())
        valueText << suffix;

    return valueText;
}

void NeoKnob::setValue (double newValue, bool sendNotification)
{
    const auto limited = juce::jlimit (minimum, maximum, newValue);

    if (juce::approximatelyEqual (limited, value))
        return;

    value = limited;
    repaint();

    if (sendNotification && onValueChange)
        onValueChange (value);
}

void NeoKnob::paint (juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat();
    auto labelArea = bounds.removeFromBottom (16.0f);
    auto valueArea = bounds.removeFromBottom (13.0f);
    auto knobArea = bounds.reduced (sizeHint == SizeHint::Primary ? 4.0f : 8.0f);

    const float size = juce::jmin (knobArea.getWidth(), knobArea.getHeight());
    auto dial = juce::Rectangle<float> (size, size).withCentre (knobArea.getCentre());
    const auto centre = dial.getCentre();
    const float normalised = getNormalised();
    const float angle = kStartAngle + normalised * kAngleRange;

    // --- Shadow under the control
    NeoHelpers::paintEllipseSoftShadow (g, dial, sizeHint == SizeHint::Primary ? 1.15f : 0.95f);

    // --- Outer rim (slightly darker metal ring)
    {
        juce::ColourGradient rim (TrapLogicColours::highlight(),
                                  dial.getX(), dial.getY(),
                                  TrapLogicColours::edgeDark(),
                                  dial.getRight(), dial.getBottom(),
                                  false);
        g.setGradientFill (rim);
        g.fillEllipse (dial);

        auto face = dial.reduced (size * 0.055f);
        juce::ColourGradient body (TrapLogicColours::surfaceRaised().brighter (0.02f),
                                   face.getCentreX() - face.getWidth() * 0.25f,
                                   face.getY(),
                                   TrapLogicColours::surface().darker (0.04f),
                                   face.getCentreX() + face.getWidth() * 0.2f,
                                   face.getBottom(),
                                   false);
        g.setGradientFill (body);
        g.fillEllipse (face);

        // Specular crescent (upper-left)
        juce::Path specular;
        specular.addCentredArc (centre.x - size * 0.04f,
                                centre.y - size * 0.05f,
                                face.getWidth() * 0.38f,
                                face.getHeight() * 0.30f,
                                -0.35f,
                                juce::MathConstants<float>::pi * 1.05f,
                                juce::MathConstants<float>::pi * 1.85f,
                                true);
        g.setColour (TrapLogicColours::highlight().withAlpha (0.55f));
        g.strokePath (specular, juce::PathStrokeType (size * 0.045f,
                                                      juce::PathStrokeType::curved,
                                                      juce::PathStrokeType::rounded));

        // Inner well for the track
        auto well = dial.reduced (size * 0.17f);
        g.setColour (TrapLogicColours::shadowContact().withAlpha (0.14f));
        g.fillEllipse (well.translated (-0.5f, -0.6f));
        g.setColour (TrapLogicColours::surfaceSunken());
        g.fillEllipse (well);
        g.setColour (TrapLogicColours::highlight().withAlpha (0.2f));
        g.drawEllipse (well.reduced (0.5f).translated (0.4f, 0.5f), 1.0f);
    }

    // --- Value track + active arc
    {
        const float trackR = size * 0.33f;
        juce::Path track;
        track.addCentredArc (centre.x, centre.y, trackR, trackR, 0.0f, kStartAngle, kEndAngle, true);
        g.setColour (TrapLogicColours::edgeDark().withAlpha (0.45f));
        g.strokePath (track, juce::PathStrokeType (size * 0.028f,
                                                   juce::PathStrokeType::curved,
                                                   juce::PathStrokeType::rounded));

        if (normalised > 0.001f)
        {
            juce::Path active;
            active.addCentredArc (centre.x, centre.y, trackR, trackR, 0.0f,
                                  kStartAngle, angle, true);
            g.setColour (accent.withAlpha (0.85f));
            g.strokePath (active, juce::PathStrokeType (size * 0.034f,
                                                        juce::PathStrokeType::curved,
                                                        juce::PathStrokeType::rounded));
        }
    }

    // --- Centre cap
    {
        auto cap = dial.reduced (size * 0.30f);
        NeoHelpers::paintEllipseSoftShadow (g, cap, 0.35f);

        juce::ColourGradient capGrad (TrapLogicColours::surfaceRaised(),
                                      cap.getCentreX(), cap.getY(),
                                      TrapLogicColours::surface().darker (0.05f),
                                      cap.getCentreX(), cap.getBottom(),
                                      false);
        g.setGradientFill (capGrad);
        g.fillEllipse (cap);

        g.setColour (TrapLogicColours::highlight().withAlpha (0.5f));
        g.drawEllipse (cap.reduced (0.8f).translated (-0.3f, -0.3f), 0.8f);
    }

    // --- Position indicator (engraved needle + tip)
    {
        const float innerR = size * 0.12f;
        const float outerR = size * 0.27f;
        const auto p0 = centre.getPointOnCircumference (innerR, angle);
        const auto p1 = centre.getPointOnCircumference (outerR, angle);

        g.setColour (TrapLogicColours::shadowContact().withAlpha (0.35f));
        g.drawLine (p0.x + 0.6f, p0.y + 0.7f, p1.x + 0.6f, p1.y + 0.7f, size * 0.035f);

        g.setColour (TrapLogicColours::textPrimary().withAlpha (0.9f));
        g.drawLine (p0.x, p0.y, p1.x, p1.y, size * 0.032f);

        g.setColour (accent);
        g.fillEllipse (p1.x - size * 0.028f, p1.y - size * 0.028f,
                       size * 0.056f, size * 0.056f);
        g.setColour (TrapLogicColours::highlight().withAlpha (0.55f));
        g.fillEllipse (p1.x - size * 0.012f, p1.y - size * 0.012f,
                       size * 0.024f, size * 0.024f);
    }

    // --- Labels
    g.setColour (TrapLogicColours::textMuted());
    g.setFont (NeoHelpers::labelFont (9.5f));
    g.drawFittedText (label, labelArea.toNearestInt(), juce::Justification::centred, 1);

    g.setColour (TrapLogicColours::textPrimary());
    g.setFont (NeoHelpers::valueFont (10.0f));
    g.drawFittedText (formatValue(), valueArea.toNearestInt(), juce::Justification::centred, 1);
}

void NeoKnob::mouseDown (const juce::MouseEvent& e)
{
    dragStartY = e.y;
    dragStartNormalised = normalisedFromValue (value);

    if (onDragStart)
        onDragStart();
}

void NeoKnob::mouseDrag (const juce::MouseEvent& e)
{
    updateFromDrag (e);
}

void NeoKnob::mouseUp (const juce::MouseEvent&)
{
    if (onDragEnd)
        onDragEnd();
}

void NeoKnob::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    if (onDragStart)
        onDragStart();

    setValue (valueFromNormalised (normalisedFromValue (value) + (double) wheel.deltaY * 0.08), true);

    if (onDragEnd)
        onDragEnd();
}

void NeoKnob::updateFromDrag (const juce::MouseEvent& e)
{
    const auto delta = (double) (dragStartY - e.y) / 145.0;
    setValue (valueFromNormalised (dragStartNormalised + delta), true);
}

//==============================================================================
NeoSelector::NeoSelector (juce::StringArray optionsToUse, juce::Colour accentToUse, int initialIndex)
    : options (std::move (optionsToUse)),
      accent (accentToUse),
      selected (juce::jlimit (0, juce::jmax (0, options.size() - 1), initialIndex))
{
}

juce::String NeoSelector::getSelectedText() const
{
    return options[selected];
}

void NeoSelector::setSelectedIndex (int newIndex, bool sendNotification)
{
    if (options.isEmpty())
        return;

    const int limited = juce::jlimit (0, options.size() - 1, newIndex);

    if (limited == selected)
        return;

    selected = limited;
    repaint();

    if (sendNotification && onSelectionChanged)
        onSelectionChanged (selected);
}

void NeoSelector::paint (juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat();
    NeoHelpers::paintRecessedSurface (g, bounds, 9.0f);

    if (options.isEmpty())
        return;

    const auto cellW = bounds.getWidth() / (float) options.size();

    for (int i = 0; i < options.size(); ++i)
    {
        auto cell = bounds.withWidth (cellW).withX (bounds.getX() + cellW * (float) i).reduced (3.0f, 3.5f);

        if (i == selected)
        {
            NeoHelpers::paintRaisedSurface (g, cell, 7.0f, 0.65f);
            g.setColour (accent.withAlpha (0.9f));
            g.fillRoundedRectangle (cell.getX() + 6.0f, cell.getBottom() - 4.0f,
                                    cell.getWidth() - 12.0f, 1.6f, 0.8f);
            g.setColour (TrapLogicColours::textPrimary());
        }
        else
        {
            g.setColour (TrapLogicColours::textMuted());
        }

        g.setFont (NeoHelpers::labelFont (9.5f));
        g.drawFittedText (options[i], cell.toNearestInt(), juce::Justification::centred, 1);
    }
}

void NeoSelector::mouseDown (const juce::MouseEvent& e)
{
    if (options.isEmpty())
        return;

    const auto cellW = (float) getWidth() / (float) options.size();
    const auto index = juce::jlimit (0, options.size() - 1, (int) (e.position.x / cellW));
    setSelectedIndex (index, true);
}

//==============================================================================
OledDisplay::OledDisplay (Mode modeToUse, juce::Colour accentToUse)
    : mode (modeToUse),
      accent (accentToUse)
{
}

void OledDisplay::setCaption (juce::String newCaption)
{
    caption = std::move (newCaption);
    repaint();
}

void OledDisplay::setSecondaryText (juce::String newText)
{
    secondary = std::move (newText);
    repaint();
}

void OledDisplay::setWaveformIndex (int newIndex)
{
    const int limited = juce::jlimit (0, 3, newIndex);

    if (limited == waveformIndex)
        return;

    waveformIndex = limited;
    repaint();
}

float OledDisplay::waveformValue (int index, float phase01)
{
    switch (index)
    {
        case 1: // Saw
            return 2.0f * phase01 - 1.0f;

        case 2: // Square
            return phase01 < 0.5f ? 1.0f : -1.0f;

        case 3: // Triangle
            return phase01 < 0.5f ? (4.0f * phase01 - 1.0f) : (3.0f - 4.0f * phase01);

        case 0: // Sine
        default:
            return std::sin (phase01 * juce::MathConstants<float>::twoPi);
    }
}

void OledDisplay::paintGrid (juce::Graphics& g, juce::Rectangle<float> area) const
{
    g.setColour (TrapLogicColours::oledTrack().withAlpha (0.65f));

    for (int i = 1; i < 4; ++i)
    {
        const float y = area.getY() + area.getHeight() * (float) i / 4.0f;
        g.drawHorizontalLine ((int) y, area.getX(), area.getRight());
    }

    for (int i = 1; i < 4; ++i)
    {
        const float x = area.getX() + area.getWidth() * (float) i / 4.0f;
        g.drawVerticalLine ((int) x, area.getY(), area.getBottom());
    }
}

void OledDisplay::paint (juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    NeoHelpers::paintOledWell (g, bounds, 8.0f);

    auto inner = bounds.reduced (10.0f, 8.0f);
    auto header = inner.removeFromTop (12.0f);

    g.setColour (accent.withAlpha (0.95f));
    g.setFont (NeoHelpers::oledFont (9.5f));
    g.drawText (caption, header, juce::Justification::centredLeft, false);

    if (secondary.isNotEmpty())
    {
        g.setColour (TrapLogicColours::oledDim());
        g.drawText (secondary, header, juce::Justification::centredRight, false);
    }

    inner.removeFromTop (5.0f);
    paintGrid (g, inner);

    switch (mode)
    {
        case Mode::Waveform: paintWaveform (g, inner); break;
        case Mode::Filter:   paintFilter (g, inner); break;
        case Mode::Envelope: paintEnvelope (g, inner); break;
        case Mode::Lfo:      paintLfo (g, inner); break;
        case Mode::Effects:  paintEffects (g, inner); break;
        case Mode::Output:   paintOutput (g, inner); break;
    }
}

void OledDisplay::paintWaveform (juce::Graphics& g, juce::Rectangle<float> area) const
{
    juce::Path path;
    const auto midY = area.getCentreY();
    const auto amp = area.getHeight() * 0.30f;

    for (int i = 0; i <= 64; ++i)
    {
        const float t = (float) i / 64.0f;
        const float x = area.getX() + t * area.getWidth();
        const float y = midY - waveformValue (waveformIndex, std::fmod (t * 2.0f, 1.0f)) * amp;
        if (i == 0) path.startNewSubPath (x, y);
        else        path.lineTo (x, y);
    }

    const bool discontinuous = (waveformIndex == 1 || waveformIndex == 2);
    const auto joint = discontinuous ? juce::PathStrokeType::mitered
                                     : juce::PathStrokeType::curved;

    g.setColour (accent.withAlpha (0.2f));
    g.strokePath (path, juce::PathStrokeType (3.5f, joint));
    g.setColour (accent.withAlpha (0.95f));
    g.strokePath (path, juce::PathStrokeType (1.4f, joint));
}

void OledDisplay::paintFilter (juce::Graphics& g, juce::Rectangle<float> area) const
{
    juce::Path path;
    path.startNewSubPath (area.getX(), area.getBottom() - 6.0f);
    path.lineTo (area.getX() + area.getWidth() * 0.52f, area.getY() + 7.0f);
    path.quadraticTo (area.getX() + area.getWidth() * 0.70f, area.getY() + 5.0f,
                      area.getRight() - 3.0f, area.getBottom() - 3.0f);

    auto fill = path;
    fill.lineTo (area.getRight(), area.getBottom());
    fill.lineTo (area.getX(), area.getBottom());
    fill.closeSubPath();
    g.setColour (accent.withAlpha (0.14f));
    g.fillPath (fill);

    g.setColour (accent);
    g.strokePath (path, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved));
}

void OledDisplay::paintEnvelope (juce::Graphics& g, juce::Rectangle<float> area) const
{
    juce::Path path;
    const auto x0 = area.getX();
    const auto x1 = area.getX() + area.getWidth() * 0.18f;
    const auto x2 = area.getX() + area.getWidth() * 0.40f;
    const auto x3 = area.getX() + area.getWidth() * 0.70f;
    const auto x4 = area.getRight();
    const auto top = area.getY() + 5.0f;
    const auto bottom = area.getBottom() - 3.0f;
    const auto sustain = area.getY() + area.getHeight() * 0.48f;

    path.startNewSubPath (x0, bottom);
    path.lineTo (x1, top);
    path.lineTo (x2, sustain);
    path.lineTo (x3, sustain);
    path.lineTo (x4, bottom);

    g.setColour (accent);
    g.strokePath (path, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved,
                                              juce::PathStrokeType::rounded));
}

void OledDisplay::paintLfo (juce::Graphics& g, juce::Rectangle<float> area) const
{
    juce::Path path;
    const auto midY = area.getCentreY();
    const auto amp = area.getHeight() * 0.28f;

    for (int i = 0; i <= 64; ++i)
    {
        const float t = (float) i / 64.0f;
        const float x = area.getX() + t * area.getWidth();
        const float tri = 2.0f * std::abs (2.0f * std::fmod (t * 3.0f, 1.0f) - 1.0f) - 1.0f;
        const float y = midY - tri * amp;
        if (i == 0) path.startNewSubPath (x, y);
        else        path.lineTo (x, y);
    }

    g.setColour (accent);
    g.strokePath (path, juce::PathStrokeType (1.4f));
}

void OledDisplay::paintEffects (juce::Graphics& g, juce::Rectangle<float> area) const
{
    for (int i = 0; i < 6; ++i)
    {
        const float t = (float) i / 5.0f;
        const float x = area.getX() + 6.0f + t * (area.getWidth() - 12.0f);
        const float h = area.getHeight() * (0.22f + 0.55f * (1.0f - t * 0.65f));
        g.setColour (accent.withAlpha (0.25f + 0.55f * (1.0f - t)));
        g.fillRoundedRectangle (x - 2.5f, area.getCentreY() - h * 0.5f, 5.0f, h, 1.5f);
    }
}

void OledDisplay::paintOutput (juce::Graphics& g, juce::Rectangle<float> area) const
{
    auto left = area.removeFromLeft (area.getWidth() * 0.46f).reduced (3.0f, 2.0f);
    auto right = area.reduced (3.0f, 2.0f);

    auto drawBar = [&g, this] (juce::Rectangle<float> r, float filled)
    {
        g.setColour (TrapLogicColours::oledTrack());
        g.fillRoundedRectangle (r, 3.0f);
        auto f = r.removeFromBottom (r.getHeight() * juce::jlimit (0.04f, 1.0f, filled));
        juce::ColourGradient grad (accent.darker (0.15f), f.getX(), f.getBottom(),
                                   accent.brighter (0.1f), f.getX(), f.getY(), false);
        g.setGradientFill (grad);
        g.fillRoundedRectangle (f, 3.0f);
    };

    drawBar (left, 0.58f);
    drawBar (right, 0.42f);
}

//==============================================================================
void OutputMeter::setLevel (float newLevel)
{
    level = juce::jlimit (0.0f, 1.0f, newLevel);
    repaint();
}

void OutputMeter::paint (juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    NeoHelpers::paintOledWell (g, bounds, 7.0f);

    auto inner = bounds.reduced (8.0f, 6.0f);
    g.setColour (TrapLogicColours::oledDim());
    g.setFont (NeoHelpers::oledFont (9.0f));
    g.drawText ("OUT", inner.removeFromLeft (26.0f), juce::Justification::centredLeft, false);

    const int segments = 24;
    const auto gap = 2.0f;
    const auto segW = (inner.getWidth() - gap * (float) (segments - 1)) / (float) segments;
    const int lit = (int) std::round (level * (float) segments);

    for (int i = 0; i < segments; ++i)
    {
        auto seg = juce::Rectangle<float> (inner.getX() + (float) i * (segW + gap),
                                           inner.getY() + 3.0f,
                                           segW,
                                           inner.getHeight() - 6.0f);

        juce::Colour c = TrapLogicColours::accent();
        if (i > segments * 0.72f) c = TrapLogicColours::accentSoft();
        if (i > segments * 0.88f) c = TrapLogicColours::accentHot();

        g.setColour (i < lit ? c : TrapLogicColours::oledTrack());
        g.fillRoundedRectangle (seg, 1.5f);
    }
}
