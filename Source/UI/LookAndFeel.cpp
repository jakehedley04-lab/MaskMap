#include "LookAndFeel.h"

namespace mm::ui
{
juce::Colour severityColour (Severity s)
{
    switch (s)
    {
        case Severity::Balanced: return colours::good;
        case Severity::Slightly: return juce::Colour (0xffe6d34a);
        case Severity::Clearly: return colours::warn;
        case Severity::Way: return colours::over;
    }
    return colours::good;
}

juce::Font font (float height, bool bold)
{
    return juce::Font (juce::FontOptions (height, bold ? juce::Font::bold : juce::Font::plain));
}

MaskMapLookAndFeel::MaskMapLookAndFeel()
{
    using namespace colours;
    setColourScheme ({ background, panel, panelLight, outline, text, accent, juce::Colours::black, panelLight, text });
    setColour (juce::ResizableWindow::backgroundColourId, background);
    setColour (juce::TextButton::buttonColourId, panelLight);
    setColour (juce::TextButton::buttonOnColourId, accent.withAlpha (0.85f));
    setColour (juce::TextButton::textColourOffId, text);
    setColour (juce::TextButton::textColourOnId, juce::Colours::black);
    setColour (juce::Label::textColourId, text);
    setColour (juce::TextEditor::backgroundColourId, panelLight);
    setColour (juce::TextEditor::textColourId, text);
    setColour (juce::TextEditor::outlineColourId, outline);
    setColour (juce::ComboBox::backgroundColourId, panelLight);
    setColour (juce::ComboBox::outlineColourId, outline);
    setColour (juce::ComboBox::textColourId, text);
    setColour (juce::PopupMenu::backgroundColourId, panel);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, accent.withAlpha (0.3f));
    setColour (juce::Slider::thumbColourId, accent);
    setColour (juce::Slider::trackColourId, accent.withAlpha (0.5f));
    setColour (juce::Slider::backgroundColourId, panelLight);
    setColour (juce::Slider::textBoxTextColourId, text);
    setColour (juce::Slider::textBoxBackgroundColourId, panelLight);
    setColour (juce::Slider::textBoxOutlineColourId, outline);
    setColour (juce::Slider::rotarySliderFillColourId, accent);
    setColour (juce::Slider::rotarySliderOutlineColourId, panelLight);
    setColour (juce::ProgressBar::foregroundColourId, accent);
    setColour (juce::ProgressBar::backgroundColourId, panelLight);
    setColour (juce::TooltipWindow::backgroundColourId, juce::Colour (0xf0262a33));
    setColour (juce::TooltipWindow::textColourId, text);
    setColour (juce::TooltipWindow::outlineColourId, outline);
    setColour (juce::ScrollBar::thumbColourId, outline);
    setColour (juce::AlertWindow::backgroundColourId, panel);
    setColour (juce::AlertWindow::textColourId, text);
    setColour (juce::AlertWindow::outlineColourId, outline);
}

void MaskMapLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& bg, bool highlighted, bool down)
{
    auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    auto c = b.getToggleState() ? b.findColour (juce::TextButton::buttonOnColourId) : bg;
    if (! b.isEnabled())
        c = c.withMultipliedAlpha (0.4f);
    else if (down)
        c = c.brighter (0.2f);
    else if (highlighted)
        c = c.brighter (0.08f);
    g.setColour (c);
    g.fillRoundedRectangle (r, 5.0f);
    g.setColour (colours::outline.withAlpha (b.isEnabled() ? 1.0f : 0.5f));
    g.drawRoundedRectangle (r, 5.0f, 1.0f);
}

juce::Font MaskMapLookAndFeel::getTextButtonFont (juce::TextButton&, int h)
{
    return font (juce::jmin (14.0f, h * 0.55f));
}

juce::Rectangle<int> MaskMapLookAndFeel::getTooltipBounds (const juce::String& tip, juce::Point<int> pos, juce::Rectangle<int> parent)
{
    juce::AttributedString s;
    s.append (tip, font (13.0f), colours::text);
    juce::TextLayout tl;
    tl.createLayoutWithBalancedLineLengths (s, 360.0f);
    const int w = (int) tl.getWidth() + 20, h = (int) tl.getHeight() + 14;
    return juce::Rectangle<int> (pos.x > parent.getCentreX() ? pos.x - (w + 12) : pos.x + 18,
                                 pos.y > parent.getCentreY() ? pos.y - (h + 8) : pos.y + 8, w, h)
        .constrainedWithin (parent);
}

void MaskMapLookAndFeel::drawTooltip (juce::Graphics& g, const juce::String& text, int width, int height)
{
    g.setColour (findColour (juce::TooltipWindow::backgroundColourId));
    g.fillRoundedRectangle (0, 0, (float) width, (float) height, 5.0f);
    g.setColour (colours::outline);
    g.drawRoundedRectangle (0.5f, 0.5f, width - 1.0f, height - 1.0f, 5.0f, 1.0f);
    juce::AttributedString s;
    s.append (text, font (13.0f), colours::text);
    juce::TextLayout tl;
    tl.createLayoutWithBalancedLineLengths (s, 360.0f);
    tl.draw (g, juce::Rectangle<float> (10, 7, width - 20.0f, height - 14.0f));
}

void styleToggleButton (juce::TextButton& b, juce::Colour on)
{
    b.setClickingTogglesState (false);
    b.setColour (juce::TextButton::buttonOnColourId, on);
    b.setColour (juce::TextButton::textColourOnId, juce::Colours::black);
}
} // namespace mm::ui
