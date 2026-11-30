#include "PluginEditor.h"

using namespace maskmap;

namespace
{
    constexpr int headerHeight = 98;

    // Window size limits per mode: { minW, minH, maxW, maxH }
    constexpr int sendLimits[] = { 340, 300, 700, 600 };
    constexpr int mainLimits[] = { 720, 480, 2400, 1600 };

    void styleLabel (juce::Label& l, float size, juce::Colour c, bool bold = false)
    {
        l.setFont (juce::FontOptions (size, bold ? juce::Font::bold : juce::Font::plain));
        l.setColour (juce::Label::textColourId, c);
        l.setJustificationType (juce::Justification::centredLeft);
        l.setMinimumHorizontalScale (0.8f);
    }

    /** Simple text page used until the real tab content is built. */
    class PlaceholderPage final : public juce::Component
    {
    public:
        PlaceholderPage (juce::String heading, juce::String body)
            : headingText (std::move (heading)), bodyText (std::move (body)) {}

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colours::background);
            auto area = getLocalBounds().reduced (24);

            g.setColour (colours::text);
            g.setFont (juce::FontOptions (20.0f, juce::Font::bold));
            g.drawText (headingText, area.removeFromTop (32), juce::Justification::centredLeft);

            g.setColour (colours::textDim);
            g.setFont (juce::FontOptions (15.0f));
            g.drawFittedText (bodyText, area.removeFromTop (120), juce::Justification::topLeft, 6);
        }

    private:
        juce::String headingText, bodyText;
    };
}

//==============================================================================
// SendView
//==============================================================================
SendView::SendView (MaskMapProcessor& p) : processor (p)
{
    for (auto* l : { &trackCaption, &statusCaption, &fixesCaption })
    {
        styleLabel (*l, 12.0f, colours::textDim);
        addAndMakeVisible (*l);
    }
    trackCaption .setText ("Track",  juce::dontSendNotification);
    statusCaption.setText ("Status", juce::dontSendNotification);
    fixesCaption .setText ("Fixes",  juce::dontSendNotification);

    styleLabel (trackName, 17.0f, colours::text, true);
    trackName.setColour (juce::Label::textWhenEditingColourId, colours::text);
    trackName.setColour (juce::Label::backgroundWhenEditingColourId, colours::panel);
    trackName.onTextChange = [this] { processor.setManualTrackName (trackName.getText()); };
    addAndMakeVisible (trackName);

    styleLabel (statusText, 15.0f, colours::text);
    statusText.setText ("Not connected", juce::dontSendNotification);
    statusText.setTooltip ("Whether this track can talk to the Main MaskMap on your master bus.");
    addAndMakeVisible (statusText);

    styleLabel (statusHint, 12.0f, colours::textDim);
    statusHint.setText ("Linking tracks to the Main arrives in a later update.", juce::dontSendNotification);
    addAndMakeVisible (statusHint);

    styleLabel (fixesText, 14.0f, colours::text);
    fixesText.setText ("No fixes applied. This track's audio is untouched.", juce::dontSendNotification);
    addAndMakeVisible (fixesText);

    refresh();
}

void SendView::refresh()
{
    const auto info = processor.getTrackInfo();
    trackColour = info.colour;

    const bool hostGaveName = info.hostName.isNotEmpty();
    trackName.setEditable (! hostGaveName, ! hostGaveName, false);
    trackName.setTooltip (hostGaveName ? "The track name, taken from your DAW."
                                       : "Your DAW didn't share the track name. Double-click to type one.");

    if (! trackName.isBeingEdited())
        trackName.setText (hostGaveName || info.manualName.isNotEmpty() ? info.displayName()
                                                                        : "Double-click to name this track",
                           juce::dontSendNotification);
    repaint();
}

void SendView::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);

    g.setColour (colours::panel);
    g.fillRect (getLocalBounds().reduced (10));
    g.setColour (colours::panelBorder);
    g.drawRect (getLocalBounds().reduced (10), 1);

    // Track colour swatch (grey if the DAW doesn't share colours)
    g.setColour (trackColour.value_or (colours::lightOff));
    g.fillRect (swatchArea);

    // Activity light: a simple on/off dot, not a moving meter (A2).
    // It stays off until track analysis exists (milestone 4).
    g.setColour (colours::lightOff);
    g.fillEllipse (lightArea.toFloat());
}

void SendView::resized()
{
    auto area = getLocalBounds().reduced (22);

    trackCaption.setBounds (area.removeFromTop (16));
    auto nameRow = area.removeFromTop (30);
    swatchArea = nameRow.removeFromLeft (8).withSizeKeepingCentre (8, 22);
    nameRow.removeFromLeft (8);
    lightArea = nameRow.removeFromRight (14).withSizeKeepingCentre (12, 12);
    trackName.setBounds (nameRow);

    area.removeFromTop (10);
    statusCaption.setBounds (area.removeFromTop (16));
    statusText.setBounds (area.removeFromTop (22));
    statusHint.setBounds (area.removeFromTop (18));

    area.removeFromTop (10);
    fixesCaption.setBounds (area.removeFromTop (16));
    fixesText.setBounds (area.removeFromTop (22));
}

//==============================================================================
// MainView
//==============================================================================
MainView::MainView()
{
    const auto tabColour = colours::panel;
    tabs.setTabBarDepth (34);
    tabs.setOutline (0);
    tabs.addTab ("Reference Check", tabColour,
                 new PlaceholderPage ("Reference Check",
                     "Compare your mix against reference tracks and get plain-English verdicts "
                     "about what's wrong and which tracks are causing it.\n\n"
                     "Loading references and analysing your mix arrives in the next update."),
                 true);
    tabs.addTab ("MaskMap", tabColour,
                 new PlaceholderPage ("MaskMap",
                     "See which tracks are covering each other up, in which frequency ranges, and when.\n\n"
                     "The clash heatmap arrives in a later update."),
                 true);
    addAndMakeVisible (tabs);

    applyButton.setEnabled (false);
    applyButton.setColour (juce::TextButton::buttonColourId, colours::accent);
    applyButton.setTooltip ("Gradually nudges your tracks with tiny EQ changes until the mix matches the reference.");
    addAndMakeVisible (applyButton);

    styleLabel (applyReason, 13.0f, colours::textDim);
    applyReason.setText ("Not available yet. This button comes to life in a later update.",
                         juce::dontSendNotification);
    addAndMakeVisible (applyReason);
}

void MainView::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
    g.setColour (colours::panelBorder);
    g.fillRect (0, getHeight() - 64, getWidth(), 1);
}

void MainView::resized()
{
    auto area = getLocalBounds();
    auto bottom = area.removeFromBottom (64).reduced (14, 12);
    applyButton.setBounds (bottom.removeFromRight (260));
    bottom.removeFromRight (12);
    applyReason.setBounds (bottom);
    tabs.setBounds (area);
}

//==============================================================================
// MaskMapEditor
//==============================================================================
MaskMapEditor::MaskMapEditor (MaskMapProcessor& p)
    : AudioProcessorEditor (&p), processor (p), shownMode (p.getMode()), sendView (p)
{
    styleLabel (title, 20.0f, colours::text, true);
    title.setText ("MaskMap", juce::dontSendNotification);
    addAndMakeVisible (title);

    styleLabel (modeExplanation, 13.0f, colours::textDim);
    addAndMakeVisible (modeExplanation);

    for (auto* b : { &mainButton, &sendButton })
    {
        b->setClickingTogglesState (true);
        b->setRadioGroupId (1001);
        b->setColour (juce::TextButton::buttonOnColourId, colours::accent);
        b->setColour (juce::TextButton::buttonColourId, colours::panel);
        addAndMakeVisible (*b);
    }
    mainButton.setConnectedEdges (juce::Button::ConnectedOnRight);
    sendButton.setConnectedEdges (juce::Button::ConnectedOnLeft);
    mainButton.setTooltip ("Use this on your master bus. It shows the full analysis and works out the fixes.");
    sendButton.setTooltip ("Use this on each track. It sends the track's sound to the Main and applies its fixes.");

    mainButton.onClick = [this] { if (! isApplyingMode && mainButton.getToggleState()) processor.setMode (Mode::Main); };
    sendButton.onClick = [this] { if (! isApplyingMode && sendButton.getToggleState()) processor.setMode (Mode::Send); };

    addChildComponent (sendView);
    addChildComponent (mainView);

    setResizable (true, true);
    applyMode (true);

    processor.addChangeListener (this);
}

MaskMapEditor::~MaskMapEditor()
{
    processor.removeChangeListener (this);
}

void MaskMapEditor::changeListenerCallback (juce::ChangeBroadcaster*)
{
    sendView.refresh();

    if (processor.getMode() != shownMode)
        applyMode (true);
}

void MaskMapEditor::applyMode (bool resizeWindow)
{
    const juce::ScopedValueSetter<bool> svs (isApplyingMode, true);

    shownMode = processor.getMode();
    const bool isMain = shownMode == Mode::Main;

    mainButton.setToggleState (isMain,   juce::dontSendNotification);
    sendButton.setToggleState (! isMain, juce::dontSendNotification);

    modeExplanation.setText (isMain ? "Main: put ONE of these on your master bus. It listens to everything and works out the fixes."
                                    : "Send: put one on each track. It reports the track to the Main and applies its fixes.",
                             juce::dontSendNotification);

    mainView.setVisible (isMain);
    sendView.setVisible (! isMain);

    if (resizeWindow)
    {
        const auto* lim = isMain ? mainLimits : sendLimits;
        const auto size = processor.getEditorSize (shownMode);
        setResizeLimits (lim[0], lim[1], lim[2], lim[3]);
        setSize (juce::jlimit (lim[0], lim[2], size.x), juce::jlimit (lim[1], lim[3], size.y));
    }

    resized();
}

void MaskMapEditor::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
    g.setColour (colours::panelBorder);
    g.fillRect (0, headerHeight - 1, getWidth(), 1);
}

void MaskMapEditor::resized()
{
    if (! isApplyingMode)
        processor.setEditorSize (shownMode, { getWidth(), getHeight() });

    auto area = getLocalBounds();
    auto header = area.removeFromTop (headerHeight).reduced (14, 10);

    auto topRow = header.removeFromTop (34);
    const int buttonW = juce::jmin (150, (topRow.getWidth() - 110) / 2);
    sendButton.setBounds (topRow.removeFromRight (buttonW));
    mainButton.setBounds (topRow.removeFromRight (buttonW));
    title.setBounds (topRow);

    header.removeFromTop (6);
    modeExplanation.setBounds (header);

    sendView.setBounds (area);
    mainView.setBounds (area);
}
