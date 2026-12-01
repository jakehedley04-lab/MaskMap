#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"
#include "UI/Theme.h"
#include "UI/SendPanel.h"
#include "UI/ReferenceTab.h"
#include "UI/MaskMapTab.h"
#include "UI/MatchingPanel.h"

//==============================================================================
/** Main mode's full window: two tabs plus the matching panel on the right. */
class MainView final : public juce::Component
{
public:
    explicit MainView (MaskMapProcessor&);
    void update (const maskmap::MainResults&, uint32_t historyCounter, bool force);
    void showTab (int index);
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    MaskMapProcessor& processor;
    maskmap::MainEngine* engine() { return processor.getMainEngine(); }

    juce::TextButton tabRef { "Reference Check" }, tabMap { "MaskMap" };
    maskmap::ui::ReferenceTab refTab;
    maskmap::ui::MaskMapTab mapTab;
    maskmap::ui::MatchingPanel matching;
    int lastSummary = -1;
    uint32_t lastHistoryCounter = 0;
};

//==============================================================================
class MaskMapEditor final : public juce::AudioProcessorEditor,
                            private juce::ChangeListener,
                            private juce::Timer
{
public:
    explicit MaskMapEditor (MaskMapProcessor&);
    ~MaskMapEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override { updateTimer(); }
    void parentHierarchyChanged() override { updateTimer(); }

    /** Tests: refresh from the latest results without waiting for the timer. */
    void refreshNow() { lastVersion = 0; timerCallback(); }
    MainView& getMainView() { return mainView; }

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void updateTimer();
    void applyMode (bool resizeWindow);
    void requestMode (maskmap::Mode m);
    void showSettingsMenu();

    MaskMapProcessor& processor;
    maskmap::Mode shownMode;
    maskmap::ui::FlatLookAndFeel lnf;

    juce::Label title, modeExplanation, banner, debugReadout;
    juce::TextButton mainButton { "Main (master bus)" }, sendButton { "Send (track)" }, settingsButton { "Settings" };

    maskmap::ui::SendPanel sendPanel;
    MainView mainView;

    juce::TooltipWindow tooltipWindow { this, 600 };
    uint64_t lastVersion = 0;
    uint32_t lastHistoryCounter = 0;
    bool isApplyingMode = false;
    int timerHz = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MaskMapEditor)
};
