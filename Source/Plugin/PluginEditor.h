#pragma once

#include "PluginProcessor.h"
#include "../UI/LookAndFeel.h"

namespace mm
{
namespace ui { class SendView; class MainView; }

/** Top of the window: the Main/Send switch with a one-line explanation, then the view for the mode. */
class MaskMapEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit MaskMapEditor (MaskMapProcessor&);
    ~MaskMapEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;

    void requestMain(); // used by the "Set as Main" shortcut too

private:
    void timerCallback() override;
    void rebuildForMode();

    MaskMapProcessor& proc;
    ui::MaskMapLookAndFeel lnf;
    juce::TooltipWindow tooltips { this, 500 };
    juce::TextButton mainButton { "Main (master bus)" }, sendButton { "Send (track)" };
    juce::Label explanation, noticeLabel;
    std::unique_ptr<ui::SendView> sendView;
    std::unique_ptr<ui::MainView> mainView;
    int lastModeCounter = -1;
    MaskMapProcessor::Mode shownMode = MaskMapProcessor::Mode::Send;
    double noticeUntil = 0;
    std::array<int, 2> lastSize[2] {};
};
} // namespace mm
