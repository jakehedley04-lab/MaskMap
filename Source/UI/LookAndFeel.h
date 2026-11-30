#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../Core/Severity.h"

namespace mm::ui
{
namespace colours
{
const juce::Colour background { 0xff14161b };
const juce::Colour panel { 0xff1c1f26 };
const juce::Colour panelLight { 0xff252a33 };
const juce::Colour outline { 0xff323844 };
const juce::Colour text { 0xffe7e9ee };
const juce::Colour textDim { 0xff9aa1ad };
const juce::Colour accent { 0xff4fc3f7 };
const juce::Colour over { 0xffef5350 };
const juce::Colour under { 0xff42a5f5 };
const juce::Colour good { 0xff66bb6a };
const juce::Colour warn { 0xffffa726 };
const juce::Colour recommended { 0xff26c6da };
const juce::Colour user { 0xffffb74d };
const juce::Colour reference { 0xffb0bec5 };
const juce::Colour mix { 0xff4fc3f7 };
} // namespace colours

juce::Colour severityColour (Severity s);
juce::Font font (float height, bool bold = false);

class MaskMapLookAndFeel : public juce::LookAndFeel_V4
{
public:
    MaskMapLookAndFeel();
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool highlighted, bool down) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    void drawTooltip (juce::Graphics&, const juce::String& text, int width, int height) override;
    juce::Rectangle<int> getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos, juce::Rectangle<int> parentArea) override;
};

/** Small helper: a TextButton that can show itself as "on" with an accent. */
void styleToggleButton (juce::TextButton&, juce::Colour onColour);
} // namespace mm::ui
