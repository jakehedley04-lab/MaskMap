#include "PluginEditor.h"
#include "../UI/SendView.h"
#include "../UI/MainView.h"

namespace mm
{
static constexpr int kHeaderHeight = 62;

MaskMapEditor::MaskMapEditor (MaskMapProcessor& p) : AudioProcessorEditor (p), proc (p)
{
    setLookAndFeel (&lnf);
    for (auto* b : { &mainButton, &sendButton })
    {
        ui::styleToggleButton (*b, ui::colours::accent);
        addAndMakeVisible (b);
    }
    mainButton.setTooltip ("Put ONE MaskMap on your master bus and set it to Main. It never changes the master audio.");
    sendButton.setTooltip ("Put MaskMap on each track in Send mode. It passes audio through untouched until you apply a fix.");
    mainButton.onClick = [this] { requestMain(); };
    sendButton.onClick = [this]
    {
        proc.requestMode (MaskMapProcessor::Mode::Send);
        rebuildForMode();
    };

    explanation.setFont (ui::font (12.5f));
    explanation.setColour (juce::Label::textColourId, ui::colours::textDim);
    addAndMakeVisible (explanation);
    noticeLabel.setFont (ui::font (12.5f, true));
    noticeLabel.setColour (juce::Label::textColourId, ui::colours::warn);
    noticeLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (noticeLabel);

    lastSize[0] = { 860, 600 };
    lastSize[1] = { 1320, 840 };
    setResizable (true, true);
    rebuildForMode();
    startTimerHz (10);
}

MaskMapEditor::~MaskMapEditor()
{
    sendView.reset();
    mainView.reset();
    setLookAndFeel (nullptr);
}

void MaskMapEditor::requestMain()
{
    if (proc.requestMode (MaskMapProcessor::Mode::Main) == MaskMapProcessor::ModeResult::Done)
    {
        rebuildForMode();
        return;
    }
    auto options = juce::MessageBoxOptions()
                       .withIconType (juce::MessageBoxIconType::WarningIcon)
                       .withTitle ("There's already a Main")
                       .withMessage ("There's already a Main MaskMap on another track. Only one can be active.\n\n"
                                     "You can keep this one as a Send, or make this one the Main (the other one switches to Send).")
                       .withButton ("Make this one the Main")
                       .withButton ("Keep this one as Send")
                       .withAssociatedComponent (this);
    juce::Component::SafePointer<MaskMapEditor> safe (this);
    juce::AlertWindow::showAsync (options, [safe] (int result)
    {
        if (safe == nullptr)
            return;
        if (result == 1)
            safe->proc.takeOverAsMain();
        safe->rebuildForMode();
    });
}

void MaskMapEditor::rebuildForMode()
{
    const auto mode = proc.getMode();
    lastModeCounter = proc.modeChangeCounter.load();
    const bool isMain = mode == MaskMapProcessor::Mode::Main;
    mainButton.setToggleState (isMain, juce::dontSendNotification);
    sendButton.setToggleState (! isMain, juce::dontSendNotification);
    explanation.setText (isMain ? "Main: goes on the master bus. Compares your mix with a reference and shows which tracks clash. Never changes the master audio."
                                : "Send: goes on a track. Streams its analysis to the Main and holds a corrective EQ that stays flat until you apply a fix.",
                         juce::dontSendNotification);

    const bool modeChanged = (isMain && mainView == nullptr) || (! isMain && sendView == nullptr);
    if (! modeChanged && (sendView != nullptr || mainView != nullptr))
        return;

    // remember the size of the view we're leaving
    if (sendView != nullptr || mainView != nullptr)
        lastSize[(size_t) (shownMode == MaskMapProcessor::Mode::Main ? 1 : 0)] = { getWidth(), getHeight() };

    sendView.reset();
    mainView.reset();
    if (isMain)
    {
        mainView = std::make_unique<ui::MainView> (proc);
        addAndMakeVisible (*mainView);
        setResizeLimits (1000, 640, 2400, 1600);
    }
    else
    {
        sendView = std::make_unique<ui::SendView> (proc);
        sendView->onSetAsMain = [this] { requestMain(); };
        addAndMakeVisible (*sendView);
        setResizeLimits (720, 480, 1800, 1200);
    }
    shownMode = mode;
    const auto& sz = lastSize[(size_t) (isMain ? 1 : 0)];
    setSize (sz[0], sz[1]);
    resized();
}

void MaskMapEditor::timerCallback()
{
    if (proc.modeChangeCounter.load() != lastModeCounter || proc.getMode() != shownMode)
        rebuildForMode();
    const auto n = proc.takeNotice();
    if (n.isNotEmpty())
    {
        noticeLabel.setText (n, juce::dontSendNotification);
        noticeUntil = juce::Time::getMillisecondCounterHiRes() + 8000.0;
    }
    if (noticeUntil > 0 && juce::Time::getMillisecondCounterHiRes() > noticeUntil)
    {
        noticeLabel.setText ({}, juce::dontSendNotification);
        noticeUntil = 0;
    }
}

void MaskMapEditor::paint (juce::Graphics& g)
{
    g.fillAll (ui::colours::background);
    auto header = getLocalBounds().removeFromTop (kHeaderHeight);
    g.setColour (ui::colours::panel);
    g.fillRect (header);
    g.setColour (ui::colours::outline);
    g.drawHorizontalLine (kHeaderHeight - 1, 0.0f, (float) getWidth());
    g.setColour (ui::colours::text);
    g.setFont (ui::font (20.0f, true));
    g.drawText ("MaskMap", header.reduced (12, 0).removeFromTop (38), juce::Justification::centredLeft);
}

void MaskMapEditor::resized()
{
    auto r = getLocalBounds();
    auto header = r.removeFromTop (kHeaderHeight).reduced (12, 6);
    auto row = header.removeFromTop (28);
    row.removeFromLeft (110);
    mainButton.setBounds (row.removeFromLeft (160).reduced (2, 0));
    sendButton.setBounds (row.removeFromLeft (130).reduced (2, 0));
    row.removeFromLeft (10);
    noticeLabel.setBounds (row);
    explanation.setBounds (header);
    if (sendView) sendView->setBounds (r);
    if (mainView) mainView->setBounds (r);
}
} // namespace mm
