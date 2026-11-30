#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"

//==============================================================================
/** Flat, dark colours used everywhere (F3: no gradients, glows or shadows). */
namespace maskmap::colours
{
    const juce::Colour background   { 0xff1b1d21 };
    const juce::Colour panel        { 0xff24272c };
    const juce::Colour panelBorder  { 0xff33373e };
    const juce::Colour text         { 0xffe6e6e6 };
    const juce::Colour textDim      { 0xff9aa0a8 };
    const juce::Colour accent       { 0xff4fa3ff };
    const juce::Colour lightOff     { 0xff4a4e55 };
}

//==============================================================================
/** Compact view shown in Send mode (on a track). */
class SendView final : public juce::Component
{
public:
    explicit SendView (MaskMapProcessor&);
    void refresh();                       // called when track info changes
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    MaskMapProcessor& processor;

    juce::Label trackCaption, trackName, statusCaption, statusText, statusHint,
                fixesCaption, fixesText;
    std::optional<juce::Colour> trackColour;
    juce::Rectangle<int> swatchArea, lightArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SendView)
};

//==============================================================================
/** Full view shown in Main mode (on the master bus). */
class MainView final : public juce::Component
{
public:
    MainView();
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    juce::TabbedComponent tabs { juce::TabbedButtonBar::TabsAtTop };
    juce::TextButton applyButton { "Apply recommended fixes" };
    juce::Label applyReason;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainView)
};

//==============================================================================
class MaskMapEditor final : public juce::AudioProcessorEditor,
                            private juce::ChangeListener
{
public:
    explicit MaskMapEditor (MaskMapProcessor&);
    ~MaskMapEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void applyMode (bool resizeWindow);

    MaskMapProcessor& processor;
    maskmap::Mode shownMode;

    juce::Label title, modeExplanation;
    juce::TextButton mainButton { "Main (master bus)" }, sendButton { "Send (track)" };

    SendView sendView;
    MainView mainView;

    juce::TooltipWindow tooltipWindow { this, 500 };

    bool isApplyingMode = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MaskMapEditor)
};
