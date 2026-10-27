#pragma once

#include <juce_graphics/juce_graphics.h>

/** Warm matte hardware palette. Light comes from the upper-left. */
namespace TrapLogicColours
{
    // Chassis / surfaces
    inline juce::Colour chassis()        { return juce::Colour (0xffd9d6cf); }
    inline juce::Colour chassisDeep()    { return juce::Colour (0xffc9c5bc); }
    inline juce::Colour surface()        { return juce::Colour (0xffebe8e1); }
    inline juce::Colour surfaceRaised()  { return juce::Colour (0xfff6f4ef); }
    inline juce::Colour surfaceSunken()  { return juce::Colour (0xffd2cec6); }

    // Lighting
    inline juce::Colour shadowSoft()     { return juce::Colour (0xff8f8a80); }
    inline juce::Colour shadowContact()  { return juce::Colour (0xff6e6a62); }
    inline juce::Colour highlight()      { return juce::Colour (0xfffffdf8); }
    inline juce::Colour edgeDark()       { return juce::Colour (0xffb0aaa0); }

    // Typography
    inline juce::Colour textPrimary()    { return juce::Colour (0xff2b2925); }
    inline juce::Colour textSecondary()  { return juce::Colour (0xff5c5850); }
    inline juce::Colour textMuted()      { return juce::Colour (0xff8a857c); }

    // OLED
    inline juce::Colour oled()           { return juce::Colour (0xff070809); }
    inline juce::Colour oledPanel()      { return juce::Colour (0xff101216); }
    inline juce::Colour oledTrack()      { return juce::Colour (0xff1c2028); }
    inline juce::Colour oledText()       { return juce::Colour (0xffc8cdd6); }
    inline juce::Colour oledDim()        { return juce::Colour (0xff6d7585); }

    // Single restrained instrument accent (+ quiet section tints)
    inline juce::Colour accent()         { return juce::Colour (0xffb8956c); }
    inline juce::Colour accentSoft()     { return juce::Colour (0xffd4b896); }
    inline juce::Colour accentHot()      { return juce::Colour (0xffc45c3e); }

    // Quiet section identity (desaturated — title pip only)
    inline juce::Colour sectionOsc()     { return juce::Colour (0xffa87868); }
    inline juce::Colour sectionFilter()  { return juce::Colour (0xff6e8fa3); }
    inline juce::Colour sectionEnv()     { return juce::Colour (0xff8a7aa8); }
    inline juce::Colour sectionMod()     { return juce::Colour (0xffa89058); }
    inline juce::Colour sectionFx()      { return juce::Colour (0xff6e9a7a); }
    inline juce::Colour sectionOut()     { return juce::Colour (0xff6e8fa3); }
}
