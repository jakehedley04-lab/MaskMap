#include "PluginEditor.h"

using namespace maskmap;
using namespace maskmap::ui;

namespace
{
    constexpr int headerHeight = 98;
    constexpr int sendLimits[] = { 360, 400, 800, 900 };   // minW, minH, maxW, maxH
    constexpr int mainLimits[] = { 1000, 640, 2800, 1800 };
}

//==============================================================================
MainView::MainView (MaskMapProcessor& p) : processor (p)
{
    for (auto* b : { &tabRef, &tabMap })
    {
        b->setClickingTogglesState (true);
        b->setRadioGroupId (1101);
        b->setConnectedEdges (juce::Button::ConnectedOnBottom);
        addAndMakeVisible (*b);
    }
    tabRef.setToggleState (true, juce::dontSendNotification);
    tabRef.onClick = [this] { if (tabRef.getToggleState()) showTab (0); };
    tabMap.onClick = [this] { if (tabMap.getToggleState()) showTab (1); };

    // Reference Check
    refTab.onLoadReference = [this] (int s, const juce::File& f) { if (auto* e = engine()) e->loadReference (s, f); };
    refTab.onRemoveReference = [this] (int s) { if (auto* e = engine()) e->removeReference (s); };
    refTab.onLiveMode = [this] (bool live) { if (auto* e = engine()) e->setLiveMode (live); };
    refTab.onCapture = [this] (bool start) { if (auto* e = engine()) { if (start) e->startCapture(); else e->stopCapture(); } };
    refTab.onSelectSection = [this] (int i) { if (auto* e = engine()) e->selectSection (i); };
    refTab.onShowInMaskMap = [this] (int clash) { showTab (1); mapTab.showClash (clash); };
    refTab.sectionCallbacks.getResults = [this] { auto* e = engine(); return e != nullptr ? e->getResults() : std::shared_ptr<const MainResults>(); };
    refTab.sectionCallbacks.add = [this] (const juce::String& n) { if (auto* e = engine()) e->addMarker (n); };
    refTab.sectionCallbacks.rename = [this] (int i, const juce::String& n) { if (auto* e = engine()) e->renameMarker (i, n); };
    refTab.sectionCallbacks.remove = [this] (int i) { if (auto* e = engine()) e->removeMarker (i); };
    refTab.sectionCallbacks.suggest = [this] { if (auto* e = engine()) e->suggestSections(); };
    addAndMakeVisible (refTab);

    // MaskMap
    mapTab.getHeatmap().getEngine = [this] { return engine(); };
    addChildComponent (mapTab);

    // Matching
    matching.onStartStop = [this] (MatchKind k)
    {
        auto* e = engine();
        if (e == nullptr) return;
        const auto r = e->getResults();
        if (r != nullptr && r->match.running) e->stopMatching();
        else e->startMatching (k);
    };
    matching.onUndo = [this] (MatchKind k) { if (auto* e = engine()) e->undo (k); };
    matching.onBackOneRound = [this] { if (auto* e = engine()) e->backOneRound(); };
    matching.onCompare = [this] (bool before) { if (auto* e = engine()) e->setCompareBefore (before); };
    addAndMakeVisible (matching);
}

void MainView::showTab (int index)
{
    tabRef.setToggleState (index == 0, juce::dontSendNotification);
    tabMap.setToggleState (index == 1, juce::dontSendNotification);
    refTab.setVisible (index == 0);
    mapTab.setVisible (index == 1);
    if (auto* e = engine())
        if (auto r = e->getResults()) update (*r, e->getHistoryChangeCounter(), true);
}

void MainView::update (const MainResults& r, uint32_t historyCounter, bool force)
{
    juce::ignoreUnused (force);
    // Only the visible tab does any work.
    if (refTab.isVisible()) refTab.update (r);
    if (mapTab.isVisible()) mapTab.update (r, historyCounter);
    matching.update (r);
    lastHistoryCounter = historyCounter;

    if (lastSummary < 0) lastSummary = r.match.summaryCounter;
    if (r.match.summaryCounter != lastSummary)
    {
        lastSummary = r.match.summaryCounter;
        juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                          .withIconType (juce::MessageBoxIconType::InfoIcon)
                                          .withTitle (r.match.lastKind == MatchKind::volume ? "Balance volumes finished" : "Matching finished")
                                          .withMessage (r.match.stopMessage + "\n\n" + r.match.summary
                                                        + "\n\nUse Before / After to compare, Back one round if the last step went too far, or Undo to remove the changes.")
                                          .withButton ("OK")
                                          .withAssociatedComponent (this),
                                      nullptr);
    }
}

void MainView::paint (juce::Graphics& g) { g.fillAll (colours::background); }

void MainView::resized()
{
    auto a = getLocalBounds();
    matching.setBounds (a.removeFromRight (juce::jlimit (320, 400, a.getWidth() / 4)));
    auto tabs = a.removeFromTop (34).reduced (12, 0).withTrimmedTop (6);
    tabRef.setBounds (tabs.removeFromLeft (160));
    tabMap.setBounds (tabs.removeFromLeft (120));
    refTab.setBounds (a);
    mapTab.setBounds (a);
}

//==============================================================================
MaskMapEditor::MaskMapEditor (MaskMapProcessor& p)
    : AudioProcessorEditor (&p), processor (p), shownMode (p.getMode()), sendPanel (p), mainView (p)
{
    setLookAndFeel (&lnf);

    styleLabel (title, 20.0f, colours::text, true);
    title.setText ("MaskMap", juce::dontSendNotification);
    addAndMakeVisible (title);
    styleLabel (modeExplanation, 13.0f, colours::textDim);
    addAndMakeVisible (modeExplanation);
    styleLabel (banner, 12.5f, colours::warn);
    addChildComponent (banner);
    styleLabel (debugReadout, 11.0f, colours::textFaint);
    debugReadout.setJustificationType (juce::Justification::centredRight);
   #if MASKMAP_DEBUG_READOUT
    addAndMakeVisible (debugReadout);
   #endif

    for (auto* b : { &mainButton, &sendButton })
    {
        b->setClickingTogglesState (true);
        b->setRadioGroupId (1001);
        addAndMakeVisible (*b);
    }
    mainButton.setConnectedEdges (juce::Button::ConnectedOnRight);
    sendButton.setConnectedEdges (juce::Button::ConnectedOnLeft);
    mainButton.setTooltip ("Use this on your master bus. It shows the full analysis and works out the fixes.");
    sendButton.setTooltip ("Use this on each track. It sends the track's sound to the Main and applies its fixes.");
    mainButton.onClick = [this] { if (! isApplyingMode && mainButton.getToggleState()) requestMode (Mode::Main); };
    sendButton.onClick = [this] { if (! isApplyingMode && sendButton.getToggleState()) requestMode (Mode::Send); };

    settingsButton.setTooltip ("Eco mode and other options.");
    settingsButton.onClick = [this] { showSettingsMenu(); };
    addChildComponent (settingsButton);

    sendPanel.onSetAsMain = [this] { requestMode (Mode::Main); };
    addChildComponent (sendPanel);
    addChildComponent (mainView);

    setResizable (true, true);
    applyMode (true);
    processor.addChangeListener (this);
}

MaskMapEditor::~MaskMapEditor()
{
    processor.removeChangeListener (this);
    setLookAndFeel (nullptr);
}

void MaskMapEditor::updateTimer()
{
    // G1: no timers or drawing while the window is closed or hidden.
    if (! isShowing()) { stopTimer(); timerHz = 0; return; }
    bool eco = true;
    if (auto* e = processor.getMainEngine()) if (auto r = e->getResults()) eco = r->eco;
    const int hz = shownMode == Mode::Main ? (eco ? 10 : 15) : 4;
    if (hz != timerHz) { timerHz = hz; startTimerHz (hz); }
}

void MaskMapEditor::timerCallback()
{
   #if MASKMAP_DEBUG_READOUT
    {
        juce::String t;
        t << "CPU " << juce::String (processor.cpuPercent.load(), 2) << "%  |  repaints " << (int) MaskMapProcessor::repaintCount.load();
        if (auto* e = processor.getMainEngine())
            t << "  |  frames " << (int) e->framesAnalysed.load() << " (silent " << (int) e->framesSkipped.load() << ")";
        else
            t << "  |  sent " << (int) processor.getSendEngine().framesSent.load() << " (silent " << (int) processor.getSendEngine().framesSkippedSilent.load() << ")";
        debugReadout.setText (t, juce::dontSendNotification);
    }
   #endif

    if (shownMode != Mode::Main) return;
    auto* e = processor.getMainEngine();
    if (e == nullptr) return;
    const auto r = e->getResults();
    const auto hc = e->getHistoryChangeCounter();
    if (r == nullptr) return;
    if (r->version == lastVersion && hc == lastHistoryCounter) return;   // nothing new: no work, no repaint
    lastVersion = r->version;
    lastHistoryCounter = hc;
    mainView.update (*r, hc, false);
    updateTimer();
}

void MaskMapEditor::changeListenerCallback (juce::ChangeBroadcaster*)
{
    sendPanel.refresh();
    if (processor.getMode() != shownMode) applyMode (true);
    if (processor.consumeLostMainRoleNotice())
    {
        banner.setText ("Another MaskMap is the Main, so this one is a Send. Only one Main can be active.", juce::dontSendNotification);
        banner.setVisible (true);
    }
}

void MaskMapEditor::requestMode (Mode m)
{
    if (m == Mode::Main && processor.anotherMainExists())
    {
        // A3: one Main per session
        applyMode (false); // put the switch back while we ask
        juce::Component::SafePointer<MaskMapEditor> safe (this);
        juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                          .withIconType (juce::MessageBoxIconType::WarningIcon)
                                          .withTitle ("There's already a Main")
                                          .withMessage ("There's already a Main MaskMap on another track. Only one can be active.")
                                          .withButton ("Keep this as Send")
                                          .withButton ("Make this the Main")
                                          .withAssociatedComponent (this),
                                      [safe] (int result)
                                      {
                                          if (safe == nullptr) return;
                                          if (result == 0) safe->processor.setMode (Mode::Main, true);   // second button
                                          safe->applyMode (true);
                                      });
        return;
    }
    banner.setVisible (false);
    processor.setMode (m);
    applyMode (true);
}

void MaskMapEditor::showSettingsMenu()
{
    auto* e = processor.getMainEngine();
    if (e == nullptr) return;
    const auto r = e->getResults();
    juce::PopupMenu menu;
    menu.addItem (1, "Eco mode: uses less CPU. Results update a bit slower.", true, r != nullptr && r->eco);
    menu.addItem (2, "Include optional fixes", true, r != nullptr && r->includeOptional);
    juce::Component::SafePointer<MaskMapEditor> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&settingsButton),
                        [safe, eco = r != nullptr && r->eco, opt = r != nullptr && r->includeOptional] (int id)
                        {
                            if (safe == nullptr) return;
                            if (auto* eng = safe->processor.getMainEngine())
                            {
                                if (id == 1) eng->setEco (! eco);
                                if (id == 2) eng->setIncludeOptional (! opt);
                            }
                            safe->updateTimer();
                        });
}

void MaskMapEditor::applyMode (bool resizeWindow)
{
    const juce::ScopedValueSetter<bool> svs (isApplyingMode, true);
    shownMode = processor.getMode();
    const bool isMain = shownMode == Mode::Main;

    mainButton.setToggleState (isMain, juce::dontSendNotification);
    sendButton.setToggleState (! isMain, juce::dontSendNotification);
    modeExplanation.setText (isMain ? "Main: put ONE of these on your master bus. It listens to everything and works out the fixes. It never changes the master bus itself."
                                    : "Send: put one on each track (last in the chain). It reports the track to the Main and applies its fixes.",
                             juce::dontSendNotification);

    mainView.setVisible (isMain);
    sendPanel.setVisible (! isMain);
    settingsButton.setVisible (isMain);
    lastVersion = 0;

    if (resizeWindow)
    {
        const auto* lim = isMain ? mainLimits : sendLimits;
        const auto size = processor.getEditorSize (shownMode);
        setResizeLimits (lim[0], lim[1], lim[2], lim[3]);
        setSize (juce::jlimit (lim[0], lim[2], size.x), juce::jlimit (lim[1], lim[3], size.y));
    }
    resized();
    updateTimer();
    if (isMain) timerCallback();
}

void MaskMapEditor::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
    g.setColour (colours::border);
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
    if (settingsButton.isVisible()) { settingsButton.setBounds (topRow.removeFromRight (90)); topRow.removeFromRight (12); }
    sendButton.setBounds (topRow.removeFromRight (buttonW));
    mainButton.setBounds (topRow.removeFromRight (buttonW));
    title.setBounds (topRow.removeFromLeft (120));
    debugReadout.setBounds (topRow.reduced (8, 0));
    header.removeFromTop (4);
    if (banner.isVisible()) banner.setBounds (header.removeFromBottom (18));
    modeExplanation.setBounds (header);

    sendPanel.setBounds (area);
    mainView.setBounds (area);
}
