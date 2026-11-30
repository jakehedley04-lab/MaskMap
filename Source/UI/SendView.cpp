#include "SendView.h"

namespace mm::ui
{
SendView::SendView (MaskMapProcessor& p) : proc (p), display (p)
{
    proc.editorOpen = true;

    nameLabel.setFont (font (13.0f));
    nameLabel.setColour (juce::Label::textColourId, colours::textDim);
    addAndMakeVisible (nameLabel);

    nameEditor.setText (proc.getUserTrackName(), false);
    nameEditor.setTextToShowWhenEmpty (proc.getHostTrackName().isNotEmpty() ? proc.getHostTrackName() : juce::String ("Name this track (e.g. Vocal)"), colours::textDim);
    nameEditor.setTooltip ("The name MaskMap uses in its advice. It comes from your DAW when possible; type here to override it.");
    nameEditor.onTextChange = [this] { proc.setUserTrackName (nameEditor.getText()); };
    addAndMakeVisible (nameEditor);

    statusLabel.setFont (font (13.0f, true));
    addAndMakeVisible (statusLabel);
    setAsMainButton.setTooltip ("Turn this instance into the Main (put it on your master bus).");
    setAsMainButton.onClick = [this] { if (onSetAsMain) onSetAsMain(); };
    addChildComponent (setAsMainButton);

    addAndMakeVisible (display);
    display.onSelectBand = [this] (int b) { selectBand (b); };

    for (int i = 0; i < kNumEqBands; ++i)
    {
        auto& b = bandButtons[(size_t) i];
        b.setButtonText (juce::String (i + 1));
        b.setTooltip ("Band " + juce::String (i + 1));
        b.onClick = [this, i] { selectBand (i); };
        addAndMakeVisible (b);
    }
    bandTitle.setFont (font (13.0f, true));
    addAndMakeVisible (bandTitle);

    bandOn.onClick = [this] { pushBandEdit(); };
    addAndMakeVisible (bandOn);
    typeBox.addItemList (bandTypeNames(), 1);
    typeBox.onChange = [this] { pushBandEdit(); };
    addAndMakeVisible (typeBox);

    auto setupSlider = [this] (juce::Slider& s, juce::Label& l, double lo, double hi, double mid, const juce::String& suffix)
    {
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 72, 20);
        s.setRange (lo, hi, 0.01);
        if (mid > 0)
            s.setSkewFactorFromMidPoint (mid);
        s.setTextValueSuffix (suffix);
        s.onValueChange = [this] { pushBandEdit(); };
        addAndMakeVisible (s);
        l.setFont (font (12.0f));
        l.setColour (juce::Label::textColourId, colours::textDim);
        addAndMakeVisible (l);
    };
    setupSlider (freqSlider, freqLabel, 20.0, 20000.0, 1000.0, " Hz");
    setupSlider (gainSlider, gainLabel, -18.0, 18.0, 0, " dB");
    setupSlider (qSlider, qLabel, 0.1, 10.0, 1.0, "");
    setupSlider (threshSlider, threshLabel, -60.0, 0.0, 0, " dB");
    freqSlider.setNumDecimalPlacesToDisplay (0);
    gainSlider.setNumDecimalPlacesToDisplay (1);
    threshSlider.setNumDecimalPlacesToDisplay (1);
    threshSlider.setTooltip ("Dynamic bands only start working when the level goes above this.");

    triggerBox.onChange = [this] { pushBandEdit(); };
    triggerBox.setTooltip ("What makes the dynamic band move: this track itself, or another track (side-chain).");
    addAndMakeVisible (triggerBox);
    triggerLabel.setFont (font (12.0f));
    triggerLabel.setColour (juce::Label::textColourId, colours::textDim);
    addAndMakeVisible (triggerLabel);

    styleToggleButton (passButton, colours::warn);
    passButton.setTooltip ("Turn the EQ off to hear the original track (your settings are kept). Press again to turn it back on.");
    passButton.onClick = [this] { proc.setPassthrough (! proc.getPassthrough()); };
    addAndMakeVisible (passButton);
    resetButton.setTooltip ("Clear the EQ back to flat.");
    resetButton.onClick = [this] { proc.resetEq(); };
    addAndMakeVisible (resetButton);

    eqSummary.setFont (font (12.5f));
    eqSummary.setColour (juce::Label::textColourId, colours::textDim);
    addAndMakeVisible (eqSummary);

    // start on the first active band, if any
    auto eq = proc.getEqSettings();
    for (int i = 0; i < kNumEqBands; ++i)
        if (eq.bands[(size_t) i].on) { selected = i; break; }
    selectBand (selected);
    timerCallback();
    startTimerHz (10);
}

SendView::~SendView() { proc.editorOpen = false; }

void SendView::selectBand (int b)
{
    selected = juce::jlimit (0, kNumEqBands - 1, b);
    display.setSelectedBand (selected);
    refreshBandControls();
}

void SendView::refreshBandControls()
{
    const juce::ScopedValueSetter<bool> svs (updating, true);
    const auto eq = proc.getEqSettings();
    const auto& b = eq.bands[(size_t) selected];
    for (int i = 0; i < kNumEqBands; ++i)
    {
        auto& btn = bandButtons[(size_t) i];
        btn.setToggleState (i == selected, juce::dontSendNotification);
        const auto& bi = eq.bands[(size_t) i];
        btn.setColour (juce::TextButton::buttonColourId, bi.on ? (bi.recommended ? colours::recommended : colours::user).withAlpha (0.35f) : colours::panelLight);
    }
    bandTitle.setText ("Band " + juce::String (selected + 1) + (b.on ? (b.recommended ? "  (from Recommended)" : "  (yours)") : "  (off)"), juce::dontSendNotification);
    bandOn.setToggleState (b.on, juce::dontSendNotification);
    typeBox.setSelectedItemIndex ((int) b.type, juce::dontSendNotification);
    if (! freqSlider.isMouseButtonDown()) freqSlider.setValue (b.freq, juce::dontSendNotification);
    if (! gainSlider.isMouseButtonDown()) gainSlider.setValue (b.gain, juce::dontSendNotification);
    if (! qSlider.isMouseButtonDown()) qSlider.setValue (b.q, juce::dontSendNotification);
    if (! threshSlider.isMouseButtonDown()) threshSlider.setValue (b.threshold, juce::dontSendNotification);
    gainSlider.setEnabled (! isCutType (b.type));

    const bool dyn = b.type == BandType::DynamicBell;
    threshSlider.setVisible (dyn);
    threshLabel.setVisible (dyn);
    triggerBox.setVisible (dyn);
    triggerLabel.setVisible (dyn);
    if (dyn)
    {
        triggerChoices = proc.getOtherSends();
        triggerBox.clear (juce::dontSendNotification);
        triggerBox.addItem ("This track itself", 1);
        int sel = 1;
        bool found = b.triggerId.isEmpty();
        for (int i = 0; i < (int) triggerChoices.size(); ++i)
        {
            triggerBox.addItem (triggerChoices[(size_t) i].second, i + 2);
            if (triggerChoices[(size_t) i].first == b.triggerId) { sel = i + 2; found = true; }
        }
        if (! found)
        {
            triggerBox.addItem (b.triggerName.isNotEmpty() ? b.triggerName + " (not found)" : juce::String ("Missing track"), 999);
            sel = 999;
        }
        triggerBox.setSelectedId (sel, juce::dontSendNotification);
    }
}

void SendView::pushBandEdit()
{
    if (updating)
        return;
    auto eq = proc.getEqSettings();
    auto b = eq.bands[(size_t) selected];
    b.on = bandOn.getToggleState();
    b.type = (BandType) juce::jmax (0, typeBox.getSelectedItemIndex());
    b.freq = (float) freqSlider.getValue();
    b.gain = (float) gainSlider.getValue();
    b.q = (float) qSlider.getValue();
    b.threshold = (float) threshSlider.getValue();
    if (b.type == BandType::DynamicBell)
    {
        const int id = triggerBox.getSelectedId();
        if (id == 1 || id == 0) { b.triggerId.clear(); b.triggerName.clear(); }
        else if (id >= 2 && id - 2 < (int) triggerChoices.size())
        {
            b.triggerId = triggerChoices[(size_t) (id - 2)].first;
            b.triggerName = triggerChoices[(size_t) (id - 2)].second;
        }
    }
    proc.setBandFromUser (selected, b);
    refreshBandControls();
}

void SendView::timerCallback()
{
    if (! isShowing())
        return;
    const auto conn = proc.getConnection();
    switch (conn)
    {
        case MaskMapProcessor::Connection::Connected:
            statusLabel.setText ("Connected to Main", juce::dontSendNotification);
            statusLabel.setColour (juce::Label::textColourId, colours::good);
            break;
        case MaskMapProcessor::Connection::NoMain:
            statusLabel.setText (juce::String (juce::CharPointer_UTF8 ("No Main found \xe2\x80\x94 set one MaskMap to Main on your master bus")), juce::dontSendNotification);
            statusLabel.setColour (juce::Label::textColourId, colours::warn);
            break;
        case MaskMapProcessor::Connection::NotConnected:
            statusLabel.setText (juce::String (juce::CharPointer_UTF8 ("Not connected \xe2\x80\x94 the Main is running in a separate process (analysis only)")), juce::dontSendNotification);
            statusLabel.setColour (juce::Label::textColourId, colours::over);
            break;
    }
    const bool showSetMain = conn == MaskMapProcessor::Connection::NoMain;
    if (setAsMainButton.isVisible() != showSetMain)
    {
        setAsMainButton.setVisible (showSetMain);
        resized();
    }

    passButton.setToggleState (proc.getPassthrough(), juce::dontSendNotification);
    const auto eq = proc.getEqSettings();
    eqSummary.setText ("EQ: " + eq.describe() + (proc.isHandEdited() ? "   (edited by hand)" : ""), juce::dontSendNotification);
    if (! nameEditor.hasKeyboardFocus (true) && proc.getUserTrackName().isEmpty() && proc.getHostTrackName().isNotEmpty())
        nameEditor.setTextToShowWhenEmpty (proc.getHostTrackName(), colours::textDim);

    meter = proc.getMeterDb();
    if (! freqSlider.isMouseButtonDown() && ! gainSlider.isMouseButtonDown() && ! qSlider.isMouseButtonDown()
        && ! threshSlider.isMouseButtonDown() && ! typeBox.isPopupActive() && ! triggerBox.isPopupActive())
        refreshBandControls();
    repaint (meterArea);
    repaint (swatchArea);
}

void SendView::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
    g.setColour (proc.getTrackColour());
    g.fillRoundedRectangle (swatchArea.toFloat(), 3.0f);

    // meter
    auto m = meterArea.toFloat();
    g.setColour (colours::panelLight);
    g.fillRoundedRectangle (m, 3.0f);
    const float norm = juce::jlimit (0.0f, 1.0f, (meter + 60.0f) / 60.0f);
    g.setColour (meter > -1.0f ? colours::over : (meter > -12.0f ? colours::warn : colours::good));
    g.fillRoundedRectangle (m.withWidth (m.getWidth() * norm), 3.0f);
    g.setColour (colours::textDim);
    g.setFont (font (10.0f));
    g.drawText (meter > -99 ? juce::String (meter, 1) + " dB" : juce::String ("silent"), m.toNearestInt(), juce::Justification::centred);
}

void SendView::resized()
{
    auto r = getLocalBounds().reduced (10, 6);
    auto top = r.removeFromTop (28);
    nameLabel.setBounds (top.removeFromLeft (42));
    swatchArea = top.removeFromLeft (14).withSizeKeepingCentre (12, 12);
    top.removeFromLeft (4);
    nameEditor.setBounds (top.removeFromLeft (200).reduced (0, 2));
    top.removeFromLeft (10);
    meterArea = top.removeFromLeft (110).reduced (0, 7);
    top.removeFromLeft (10);
    if (setAsMainButton.isVisible())
        setAsMainButton.setBounds (top.removeFromRight (100).reduced (0, 2));
    statusLabel.setBounds (top);

    r.removeFromTop (4);
    auto bottom = r.removeFromBottom (28);
    passButton.setBounds (bottom.removeFromLeft (120).reduced (0, 2));
    bottom.removeFromLeft (6);
    resetButton.setBounds (bottom.removeFromLeft (80).reduced (0, 2));
    bottom.removeFromLeft (10);
    eqSummary.setBounds (bottom);

    r.removeFromBottom (4);
    auto controls = r.removeFromBottom (92);
    auto bandRow = controls.removeFromTop (26);
    for (auto& b : bandButtons)
        b.setBounds (bandRow.removeFromLeft (30).reduced (2, 1));
    bandRow.removeFromLeft (10);
    bandTitle.setBounds (bandRow.removeFromLeft (230));
    bandOn.setBounds (bandRow.removeFromLeft (56));
    typeBox.setBounds (bandRow.removeFromLeft (130).reduced (0, 1));

    auto row1 = controls.removeFromTop (30);
    auto row2 = controls.removeFromTop (30);
    const int half = row1.getWidth() / 2;
    auto place = [] (juce::Rectangle<int> area, juce::Label& l, juce::Component& c)
    {
        l.setBounds (area.removeFromLeft (80));
        c.setBounds (area.reduced (0, 4));
    };
    place (row1.removeFromLeft (half).reduced (0, 0), freqLabel, freqSlider);
    place (row1, gainLabel, gainSlider);
    place (row2.removeFromLeft (half), qLabel, qSlider);
    auto dynArea = row2;
    threshLabel.setBounds (dynArea.removeFromLeft (70));
    threshSlider.setBounds (dynArea.removeFromLeft (dynArea.getWidth() / 2).reduced (0, 4));
    triggerLabel.setBounds (dynArea.removeFromLeft (80));
    triggerBox.setBounds (dynArea.reduced (0, 3));

    r.removeFromBottom (4);
    display.setBounds (r);
}
} // namespace mm::ui
