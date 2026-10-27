#pragma once

#include "TrapLogicColours.h"

/** Shared neumorphic drawing primitives. Light source: upper-left. */
namespace NeoHelpers
{
    inline juce::Font brandFont (float height = 20.0f)
    {
        return juce::Font (juce::FontOptions().withHeight (height).withStyleFlags (juce::Font::bold));
    }

    inline juce::Font sectionFont (float height = 11.5f)
    {
        return juce::Font (juce::FontOptions().withHeight (height).withStyleFlags (juce::Font::bold));
    }

    inline juce::Font labelFont (float height = 10.0f)
    {
        return juce::Font (juce::FontOptions().withHeight (height));
    }

    inline juce::Font valueFont (float height = 10.5f)
    {
        return juce::Font (juce::FontOptions().withHeight (height).withStyleFlags (juce::Font::bold));
    }

    inline juce::Font oledFont (float height = 10.0f)
    {
        return juce::Font (juce::FontOptions().withHeight (height));
    }

    //--------------------------------------------------------------------------
    inline void paintChassis (juce::Graphics& g, juce::Rectangle<float> bounds)
    {
        juce::ColourGradient grad (TrapLogicColours::chassis().brighter (0.04f),
                                   bounds.getX(), bounds.getY(),
                                   TrapLogicColours::chassisDeep(),
                                   bounds.getX(), bounds.getBottom(),
                                   false);
        g.setGradientFill (grad);
        g.fillRect (bounds);

        // Soft vignette edges
        g.setColour (TrapLogicColours::shadowSoft().withAlpha (0.08f));
        g.fillRect (bounds.removeFromTop (1.0f));
    }

    //--------------------------------------------------------------------------
    /** Soft multi-layer drop shadow, offset toward lower-right. */
    inline void paintSoftShadow (juce::Graphics& g,
                                 juce::Rectangle<float> bounds,
                                 float corner,
                                 float strength = 1.0f)
    {
        for (int i = 5; i >= 1; --i)
        {
            const float t = (float) i;
            const float alpha = (0.028f * t) * strength;
            g.setColour (TrapLogicColours::shadowSoft().withAlpha (alpha));
            g.fillRoundedRectangle (bounds.translated (t * 0.55f, t * 0.75f).expanded (t * 0.35f),
                                    corner + t * 0.25f);
        }

        g.setColour (TrapLogicColours::shadowContact().withAlpha (0.14f * strength));
        g.fillRoundedRectangle (bounds.translated (1.2f, 1.8f), corner);
    }

    //--------------------------------------------------------------------------
    inline void paintRaisedSurface (juce::Graphics& g,
                                    juce::Rectangle<float> bounds,
                                    float corner,
                                    float elevation = 1.0f)
    {
        paintSoftShadow (g, bounds, corner, elevation);

        // Upper-left light catch (behind body)
        g.setColour (TrapLogicColours::highlight().withAlpha (0.55f * elevation));
        g.fillRoundedRectangle (bounds.translated (-0.8f, -0.9f), corner);

        // Body
        juce::ColourGradient body (TrapLogicColours::surfaceRaised(),
                                   bounds.getX(), bounds.getY(),
                                   TrapLogicColours::surface(),
                                   bounds.getX(), bounds.getBottom(),
                                   false);
        g.setGradientFill (body);
        g.fillRoundedRectangle (bounds, corner);

        // Inner top highlight
        {
            juce::Path hi;
            auto r = bounds.reduced (1.0f);
            hi.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), juce::jmin (10.0f, r.getHeight() * 0.35f),
                                    corner - 1.0f, corner - 1.0f, true, true, false, false);
            g.setColour (TrapLogicColours::highlight().withAlpha (0.55f));
            g.fillPath (hi);
        }

        // Lower edge contact darkening
        {
            juce::Path lo;
            auto r = bounds.reduced (1.0f);
            lo.addRoundedRectangle (r.getX(), r.getBottom() - 8.0f, r.getWidth(), 8.0f,
                                    corner - 1.0f, corner - 1.0f, false, false, true, true);
            g.setColour (TrapLogicColours::shadowSoft().withAlpha (0.10f));
            g.fillPath (lo);
        }

        // Hairline edge
        g.setColour (TrapLogicColours::highlight().withAlpha (0.65f));
        g.drawRoundedRectangle (bounds.reduced (0.5f).translated (-0.2f, -0.2f), corner, 0.7f);
        g.setColour (TrapLogicColours::edgeDark().withAlpha (0.35f));
        g.drawRoundedRectangle (bounds.reduced (0.5f).translated (0.3f, 0.4f), corner, 0.8f);
    }

    //--------------------------------------------------------------------------
    inline void paintRecessedSurface (juce::Graphics& g,
                                      juce::Rectangle<float> bounds,
                                      float corner,
                                      juce::Colour fill = TrapLogicColours::surfaceSunken())
    {
        // Outer lip highlight (bottom-right) and shade (top-left)
        g.setColour (TrapLogicColours::highlight().withAlpha (0.45f));
        g.fillRoundedRectangle (bounds.translated (1.0f, 1.1f), corner);

        g.setColour (TrapLogicColours::shadowContact().withAlpha (0.22f));
        g.fillRoundedRectangle (bounds.translated (-0.7f, -0.8f), corner);

        juce::ColourGradient well (fill.darker (0.06f),
                                   bounds.getX(), bounds.getY(),
                                   fill.brighter (0.03f),
                                   bounds.getX(), bounds.getBottom(),
                                   false);
        g.setGradientFill (well);
        g.fillRoundedRectangle (bounds, corner);

        // Inner top shade
        g.setColour (TrapLogicColours::shadowContact().withAlpha (0.18f));
        g.drawRoundedRectangle (bounds.reduced (0.8f), juce::jmax (0.0f, corner - 1.0f), 1.1f);

        g.setColour (TrapLogicColours::highlight().withAlpha (0.25f));
        g.drawLine (bounds.getX() + corner,
                    bounds.getBottom() - 1.0f,
                    bounds.getRight() - corner,
                    bounds.getBottom() - 1.0f,
                    1.0f);
    }

    //--------------------------------------------------------------------------
    inline void paintOledWell (juce::Graphics& g,
                               juce::Rectangle<float> bounds,
                               float corner = 8.0f)
    {
        // Bezel recess into chassis
        paintRecessedSurface (g, bounds.expanded (2.5f), corner + 1.5f, TrapLogicColours::chassisDeep());

        auto screen = bounds;
        g.setColour (TrapLogicColours::oled());
        g.fillRoundedRectangle (screen, corner);

        // Soft inner vignette (top darker)
        juce::ColourGradient vignette (juce::Colours::black.withAlpha (0.45f),
                                       screen.getCentreX(), screen.getY(),
                                       juce::Colours::transparentBlack,
                                       screen.getCentreX(), screen.getCentreY() + 8.0f,
                                       false);
        g.setGradientFill (vignette);
        g.fillRoundedRectangle (screen, corner);

        // Inner edge ring
        g.setColour (juce::Colours::black.withAlpha (0.65f));
        g.drawRoundedRectangle (screen.reduced (0.6f), corner - 0.5f, 1.2f);

        g.setColour (juce::Colours::white.withAlpha (0.045f));
        g.drawRoundedRectangle (screen.reduced (1.4f), corner - 1.0f, 0.8f);
    }

    //--------------------------------------------------------------------------
    inline void paintEllipseSoftShadow (juce::Graphics& g, juce::Rectangle<float> dial, float strength = 1.0f)
    {
        for (int i = 4; i >= 1; --i)
        {
            const float t = (float) i;
            g.setColour (TrapLogicColours::shadowSoft().withAlpha ((0.04f * t) * strength));
            g.fillEllipse (dial.translated (t * 0.5f, t * 0.7f).expanded (t * 0.4f));
        }

        g.setColour (TrapLogicColours::shadowContact().withAlpha (0.16f * strength));
        g.fillEllipse (dial.translated (1.0f, 1.6f));
    }
}
