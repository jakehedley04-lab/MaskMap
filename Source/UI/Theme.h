#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../Engine/MainTypes.h"

// Flat, dark colours used everywhere (F3: no gradients, glows or shadows).
namespace maskmap::ui
{
    namespace colours
    {
        const juce::Colour background  { 0xff1b1d21 };
        const juce::Colour panel       { 0xff24272c };
        const juce::Colour panelLight  { 0xff2d3137 };
        const juce::Colour border      { 0xff363a41 };
        const juce::Colour text        { 0xffe6e6e6 };
        const juce::Colour textDim     { 0xff9aa0a8 };
        const juce::Colour textFaint   { 0xff6b7078 };
        const juce::Colour accent      { 0xff4fa3ff };
        const juce::Colour good        { 0xff52b788 };
        const juce::Colour warn        { 0xffe0b84a };
        const juce::Colour over        { 0xffe0604a };   // too much
        const juce::Colour under       { 0xff4a8fe0 };   // too little
        const juce::Colour lightOff    { 0xff4a4e55 };
        const juce::Colour lightOn     { 0xff52d273 };
        const juce::Colour reference   { 0xffd0d0d0 };
        const juce::Colour hot         { 0xffff5a36 };
    }

    inline juce::Colour severityColour (float diffDb)
    {
        const int s = severityOf (diffDb);
        if (s == 0) return colours::good;
        const auto base = s > 0 ? colours::over : colours::under;
        const float t = std::abs (s) == 1 ? 0.55f : (std::abs (s) == 2 ? 0.8f : 1.0f);
        return colours::panelLight.interpolatedWith (base, t);
    }

    inline juce::String severityWord (float diffDb)
    {
        switch (severityOf (diffDb))
        {
            case 0:  return "balanced";
            case 1:  return "bit high";
            case 2:  return "high";
            case 3:  return "way high";
            case -1: return "bit low";
            case -2: return "low";
            default: return "way low";
        }
    }

    inline juce::Font font (float size, bool bold = false) { return juce::Font (juce::FontOptions (size, bold ? juce::Font::bold : juce::Font::plain)); }

    inline juce::Colour trackColour (const TrackSummary& t, int index)
    {
        if (t.colour.has_value()) return t.colour->withAlpha (1.0f);
        static const juce::uint32 palette[] = { 0xff5fa8d3, 0xffe9a23b, 0xff8ac926, 0xffc77dff, 0xffff6b6b, 0xff4ecdc4, 0xffffd166, 0xff9d8189 };
        return juce::Colour (palette[index % 8]);
    }

    inline void styleLabel (juce::Label& l, float size, juce::Colour c, bool bold = false)
    {
        l.setFont (font (size, bold));
        l.setColour (juce::Label::textColourId, c);
        l.setJustificationType (juce::Justification::centredLeft);
        l.setMinimumHorizontalScale (0.85f);
    }

    /** Flat look-and-feel: plain rectangles, no shading. */
    class FlatLookAndFeel final : public juce::LookAndFeel_V4
    {
    public:
        FlatLookAndFeel()
        {
            setColourScheme (getDarkColourScheme());
            setColour (juce::ResizableWindow::backgroundColourId, colours::background);
            setColour (juce::TextButton::buttonColourId, colours::panelLight);
            setColour (juce::TextButton::buttonOnColourId, colours::accent);
            setColour (juce::TextButton::textColourOffId, colours::text);
            setColour (juce::TextButton::textColourOnId, juce::Colours::white);
            setColour (juce::ComboBox::backgroundColourId, colours::panelLight);
            setColour (juce::ComboBox::outlineColourId, colours::border);
            setColour (juce::PopupMenu::backgroundColourId, colours::panel);
            setColour (juce::TooltipWindow::backgroundColourId, colours::panelLight);
            setColour (juce::TooltipWindow::textColourId, colours::text);
            setColour (juce::ScrollBar::thumbColourId, colours::border.brighter (0.3f));
            setColour (juce::AlertWindow::backgroundColourId, colours::panel);
        }

        void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& bg, bool over, bool down) override
        {
            auto c = bg;
            if (! b.isEnabled()) c = c.withMultipliedSaturation (0.4f).withMultipliedBrightness (0.7f);
            else if (down) c = c.brighter (0.15f);
            else if (over) c = c.brighter (0.07f);
            g.setColour (c);
            g.fillRect (b.getLocalBounds());
            g.setColour (colours::border);
            g.drawRect (b.getLocalBounds(), 1);
        }

        juce::Font getTextButtonFont (juce::TextButton&, int h) override { return font (juce::jmin (15.0f, h * 0.5f)); }
    };
}
