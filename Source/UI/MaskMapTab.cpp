#include "MaskMapTab.h"

namespace mm::ui
{
// ============================================================================ TrackRow
MaskMapTab::TrackRow::TrackRow (MainContext& c, const juce::String& k) : ctx (c), key (k)
{
    recButton.onClick = [this] { ctx.recommend ({ key }); };
    styleToggleButton (passButton, colours::warn);
    passButton.onClick = [this] { ctx.proc.setTrackPassthrough (key, ! passButton.getToggleState()); };
    undoButton.onClick = [this] { ctx.proc.undoTrack (key); };
    undoButton.setTooltip ("Undo the last Recommended change on this track.");
    for (auto* b : { &recButton, &passButton, &undoButton })
        addAndMakeVisible (b);
    refresh();
}

void MaskMapTab::TrackRow::refresh()
{
    const int idx = ctx.trackIndex (key);
    if (idx < 0)
        return;
    const auto& t = ctx.snap->tracks[(size_t) idx];
    const auto& st = ctx.snap->status[(size_t) idx];
    name = displayName (t);
    colour = t.colour;
    connected = st.connected;
    status = ! st.connected ? juce::String ("Not connected (different process): analysis only")
                            : (st.passthrough ? "Pass-through (EQ off): " : "EQ: ") + st.eqDescription + (st.handEdited ? " (edited by hand)" : "");
    juce::String why;
    const bool can = ctx.canRecommend ({ key }, why);
    recButton.setEnabled (can);
    recButton.setTooltip (can ? "Recommended EQ for " + name + ":\n" + ctx.previewFor ({ key }) : why);
    passButton.setEnabled (st.connected);
    passButton.setToggleState (st.passthrough, juce::dontSendNotification);
    passButton.setTooltip (st.connected ? "Turn this track's EQ off to hear the original (settings are kept). Press again to turn it back on."
                                        : "Not connected: this Send runs in a different process.");
    undoButton.setEnabled (st.connected && st.hasUndo);
    repaint();
}

void MaskMapTab::TrackRow::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (2, 2);
    g.setColour (colours::panelLight);
    g.fillRoundedRectangle (r, 5.0f);
    g.setColour (colour);
    g.fillRoundedRectangle (r.removeFromLeft (5), 2.0f);
    auto text = r.reduced (8, 4).removeFromTop (36);
    g.setColour (connected ? colours::text : colours::textDim);
    g.setFont (font (13.5f, true));
    g.drawText (name, text.removeFromTop (17), juce::Justification::centredLeft);
    g.setColour (colours::textDim);
    g.setFont (font (11.5f));
    g.drawFittedText (status, text.toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
}

void MaskMapTab::TrackRow::resized()
{
    auto r = getLocalBounds().reduced (12, 5).removeFromBottom (24);
    recButton.setBounds (r.removeFromLeft (110));
    r.removeFromLeft (5);
    passButton.setBounds (r.removeFromLeft (105));
    r.removeFromLeft (5);
    undoButton.setBounds (r.removeFromLeft (60));
}

// ============================================================================ FixRow
MaskMapTab::FixRow::FixRow (MainContext& c, const FixItem& f) : ctx (c), item (f)
{
    recButton.onClick = [this] { ctx.recommend (ctx.trackKeysForFix (item)); };
    showButton.onClick = [this] { if (ctx.showRegion) ctx.showRegion (item.regionKey); };
    showButton.setTooltip ("Show this clash on the heatmap");
    addChildComponent (recButton);
    addChildComponent (showButton);
    refresh();
}

void MaskMapTab::FixRow::refresh()
{
    if (auto* f = ctx.findFix (item.key))
        item = *f;
    const bool hasMoves = ! item.done && ! item.moves.empty();
    recButton.setVisible (hasMoves);
    showButton.setVisible (item.regionKey.isNotEmpty() && ! item.done);
    if (hasMoves)
    {
        auto keys = ctx.trackKeysForFix (item);
        juce::String why;
        const bool can = ctx.canRecommend (keys, why);
        recButton.setEnabled (can);
        recButton.setTooltip (can ? "Recommended EQ:\n" + ctx.previewFor (keys) : why);
    }
    repaint();
}

int MaskMapTab::FixRow::heightForWidth (int w) const
{
    juce::AttributedString a;
    a.append (item.text, font (12.5f), colours::text);
    juce::TextLayout t;
    t.createLayout (a, (float) w - 40.0f);
    return (int) t.getHeight() + 16 + (recButton.isVisible() || showButton.isVisible() ? 28 : 0);
}

void MaskMapTab::FixRow::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (2, 2);
    g.setColour (colours::panelLight.withAlpha (item.done ? 0.45f : 1.0f));
    g.fillRoundedRectangle (r, 5.0f);
    auto tick = r.removeFromLeft (28).removeFromTop (28).withSizeKeepingCentre (16, 16);
    g.setColour (item.done ? colours::good : colours::outline);
    if (item.done)
    {
        g.fillRoundedRectangle (tick, 3.0f);
        juce::Path p;
        p.startNewSubPath (tick.getX() + 3.5f, tick.getCentreY());
        p.lineTo (tick.getX() + 7.0f, tick.getBottom() - 4.0f);
        p.lineTo (tick.getRight() - 3.0f, tick.getY() + 4.0f);
        g.setColour (juce::Colours::black);
        g.strokePath (p, juce::PathStrokeType (2.0f));
    }
    else
        g.drawRoundedRectangle (tick, 3.0f, 1.5f);

    auto text = r.reduced (4, 6);
    juce::AttributedString a;
    a.append (item.text, font (12.5f), item.done ? colours::textDim : colours::text);
    juce::TextLayout t;
    t.createLayout (a, text.getWidth() - 8.0f);
    t.draw (g, text.removeFromTop (t.getHeight()));
    if (item.optional && ! item.done)
    {
        g.setColour (colours::textDim);
        g.setFont (font (11.0f, true));
        g.drawText ("optional", getLocalBounds().reduced (10, 6).removeFromBottom (22).removeFromLeft (80), juce::Justification::centredLeft);
    }
}

void MaskMapTab::FixRow::resized()
{
    auto r = getLocalBounds().reduced (10, 6).removeFromBottom (22);
    if (recButton.isVisible()) recButton.setBounds (r.removeFromRight (110));
    r.removeFromRight (5);
    if (showButton.isVisible()) showButton.setBounds (r.removeFromRight (60));
}

// ============================================================================ MaskMapTab
MaskMapTab::MaskMapTab (MainContext& c) : ctx (c), heatmap (c)
{
    addAndMakeVisible (heatmap);
    heatmap.onRegionSelected = [this] (const juce::String&) { updateDetails(); };

    for (auto* l : { &summary, &tracksTitle, &fixesTitle })
    {
        l->setFont (font (13.5f, true));
        addAndMakeVisible (l);
    }
    for (auto* l : { &details, &balance })
    {
        l->setFont (font (12.5f));
        l->setJustificationType (juce::Justification::topLeft);
        l->setColour (juce::Label::backgroundColourId, colours::panel);
        l->setColour (juce::Label::textColourId, colours::text);
        l->setBorderSize ({ 8, 10, 8, 10 });
        addAndMakeVisible (l);
    }

    applyAll.setTooltip ("Apply Recommended to every connected track at once (one Undo all for the whole batch).");
    applyAll.onClick = [this]
    {
        bool anyHand = false;
        for (auto& st : ctx.snap->status)
            anyHand |= st.handEdited;
        if (! anyHand)
        {
            ctx.proc.applyAll (false);
            return;
        }
        auto opts = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::QuestionIcon)
                        .withTitle ("Some tracks have hand edits")
                        .withMessage ("You've edited the EQ by hand on some tracks. Replace those edits too?")
                        .withButton ("Replace them too").withButton ("Skip those tracks").withAssociatedComponent (this);
        auto* proc = &ctx.proc;
        juce::AlertWindow::showAsync (opts, [proc] (int result) { proc->applyAll (result == 1); });
    };
    undoAll.setTooltip ("Undo the last Apply all.");
    undoAll.onClick = [this] { ctx.proc.undoAll(); };
    styleToggleButton (bypassAll, colours::warn);
    bypassAll.setTooltip ("Turn every Send's EQ off (and back on) for a quick before/after.");
    bypassAll.onClick = [this] { ctx.proc.setBypassAll (! ctx.proc.getBypassAll()); };
    clearDone.setTooltip ("Remove ticked-off items from the fix list.");
    clearDone.onClick = [this] { if (auto* e = ctx.proc.getMainEngine()) e->clearDoneItems(); };
    for (auto* b : { &applyAll, &undoAll, &bypassAll, &clearDone })
        addAndMakeVisible (b);

    trackView.setViewedComponent (&trackContent, false);
    trackView.setScrollBarsShown (true, false);
    addAndMakeVisible (trackView);
    fixView.setViewedComponent (&fixContent, false);
    fixView.setScrollBarsShown (true, false);
    addAndMakeVisible (fixView);
    snapshotChanged();
    startTimerHz (4);
}

void MaskMapTab::selectRegion (const juce::String& key)
{
    heatmap.selectRegion (key);
    updateDetails();
}

void MaskMapTab::timerCallback()
{
    if (! isShowing())
        return;
    for (auto* r : trackRows) r->refresh();
    for (auto* r : fixRows) r->refresh();
    bypassAll.setToggleState (ctx.proc.getBypassAll(), juce::dontSendNotification);
    undoAll.setEnabled (ctx.proc.canUndoAll());
}

void MaskMapTab::snapshotChanged()
{
    const auto& snap = *ctx.snap;
    heatmap.snapshotChanged();
    int open = 0, clashes = (int) snap.regions.size();
    for (auto& f : snap.out.fixes)
        open += f.done ? 0 : 1;
    summary.setText (juce::String ((int) snap.tracks.size()) + " tracks   |   " + juce::String (clashes) + " clashes   |   "
                         + juce::String (open) + " things to fix" + (snap.liveMode ? "   (live, last 10 s)" : "   (captured)"),
                     juce::dontSendNotification);
    rebuildTrackRows();
    rebuildFixRows();
    updateDetails();
    updateBalance();
    applyAll.setEnabled (! snap.tracks.empty());
}

void MaskMapTab::rebuildTrackRows()
{
    juce::StringArray keys;
    for (auto& t : ctx.snap->tracks)
        keys.add (t.key);
    if (keys != trackKeys)
    {
        trackKeys = keys;
        trackRows.clear();
        for (auto& k : keys)
            trackContent.addAndMakeVisible (trackRows.add (new TrackRow (ctx, k)));
        resized();
    }
    else
        for (auto* r : trackRows)
            r->refresh();
}

void MaskMapTab::rebuildFixRows()
{
    juce::StringArray keys;
    for (auto& f : ctx.snap->out.fixes)
        keys.add (f.key + (f.done ? "#d" : "") + f.text);
    if (keys != fixKeys)
    {
        fixKeys = keys;
        fixRows.clear();
        for (auto& f : ctx.snap->out.fixes)
            fixContent.addAndMakeVisible (fixRows.add (new FixRow (ctx, f)));
        resized();
    }
}

void MaskMapTab::updateDetails()
{
    const auto key = heatmap.getSelectedRegion();
    const auto& snap = *ctx.snap;
    for (auto& r : snap.regions)
    {
        if (r.key != key)
            continue;
        const auto& a = snap.tracks[(size_t) r.trackA];
        const auto& b = snap.tracks[(size_t) r.trackB];
        juce::String s;
        s << displayName (a) << " vs " << displayName (b) << ", " << r.rangeText() << "\n";
        s << "Severity: " << juce::String (r.score, 1) << " (" << juce::String (juce::roundToInt (r.meanStrength * 100)) << "% overlap strength)\n";
        s << "Clashing for " << juce::String (r.clashSeconds, 1) << " s";
        if (r.bothActiveSeconds > 0)
            s << " of the " << juce::String (r.bothActiveSeconds, 1) << " s either one plays there";
        s << (r.intermittent ? " (only some of the time: a dynamic EQ fits)\n" : "\n");
        if (! r.sections.isEmpty())
            s << "Sections: " << r.sections.joinIntoString (", ") << "\n";
        juce::StringArray times;
        for (size_t i = 0; i < r.spans.size() && i < 6; ++i)
        {
            const int t0 = (int) r.spans[i].first, t1 = (int) std::ceil (r.spans[i].second);
            times.add (juce::String (t0 / 60) + ":" + juce::String (t0 % 60).paddedLeft ('0', 2) + "-" + juce::String (t1 / 60) + ":" + juce::String (t1 % 60).paddedLeft ('0', 2));
        }
        if (! times.isEmpty())
            s << "When: " << times.joinIntoString (", ") << (r.spans.size() > 6 ? " ..." : "") << "\n";
        s << displayName (a) << " is about " << juce::String (r.meanDiffDb, 1) << " dB louder there.\n";
        if (auto* f = ctx.findFix (r.key))
            s << "\nFix: " << f->text;
        details.setText (s, juce::dontSendNotification);
        return;
    }
    details.setText (snap.regions.empty() ? "No clashes found. Clashes light up on the heatmap when two tracks are both loud and within 6 dB of each other in the same range."
                                          : "Click a glowing box on the heatmap to see who's clashing, where and when.",
                     juce::dontSendNotification);
}

void MaskMapTab::updateBalance()
{
    const auto& snap = *ctx.snap;
    if (! snap.hasReference)
    {
        balance.setText ("Balance view: load a reference in the Reference Check tab to see which bands are lacking or excessive, and which tracks cause it.",
                         juce::dontSendNotification);
        return;
    }
    if (! snap.mix.valid)
    {
        balance.setText ("Balance view: waiting for mix audio.", juce::dontSendNotification);
        return;
    }
    juce::String s ("Balance vs reference:\n");
    for (int k = 0; k < kNumSummaryBands; ++k)
    {
        const float d = snap.diff[(size_t) k];
        const auto sev = severityFor (d);
        s << summaryBands()[(size_t) k].name << ": ";
        if (sev == Severity::Balanced)
            s << "balanced";
        else
        {
            s << (d > 0 ? "excessive" : "lacking") << " (" << (d > 0 ? "+" : "") << juce::String (d, 1) << " dB)";
            juce::StringArray parts;
            for (auto& [t, share] : snap.out.summaryShares[(size_t) k])
                if (parts.size() < 3 && share >= 0.05f)
                    parts.add (displayName (snap.tracks[(size_t) t]) + " " + juce::String (juce::roundToInt (share * 100)) + "%");
            if (! parts.isEmpty())
                s << ": " << parts.joinIntoString (", ");
        }
        s << "\n";
    }
    balance.setText (s, juce::dontSendNotification);
}

void MaskMapTab::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
}

void MaskMapTab::resized()
{
    auto r = getLocalBounds().reduced (10, 4);
    auto top = r.removeFromTop (30);
    clearDone.setBounds (top.removeFromRight (110).reduced (2));
    bypassAll.setBounds (top.removeFromRight (100).reduced (2));
    undoAll.setBounds (top.removeFromRight (90).reduced (2));
    applyAll.setBounds (top.removeFromRight (90).reduced (2));
    summary.setBounds (top);
    r.removeFromTop (4);

    auto right = r.removeFromRight (juce::jmax (330, (int) (r.getWidth() * 0.34f)));
    r.removeFromRight (8);
    auto bottom = r.removeFromBottom ((int) (r.getHeight() * 0.32f));
    heatmap.setBounds (r);
    bottom.removeFromTop (6);
    details.setBounds (bottom.removeFromLeft (bottom.getWidth() / 2).withTrimmedRight (4));
    balance.setBounds (bottom.withTrimmedLeft (4));

    tracksTitle.setBounds (right.removeFromTop (22));
    auto tracksArea = right.removeFromTop (juce::jmin ((int) trackRows.size() * 76 + 4, (int) (right.getHeight() * 0.45f)));
    trackView.setBounds (tracksArea);
    const int tw = tracksArea.getWidth() - trackView.getScrollBarThickness();
    int y = 0;
    for (auto* row : trackRows)
    {
        row->setBounds (0, y, tw, 74);
        y += 76;
    }
    trackContent.setSize (tw, juce::jmax (y, 1));

    right.removeFromTop (6);
    fixesTitle.setBounds (right.removeFromTop (22));
    fixView.setBounds (right);
    const int fw = right.getWidth() - fixView.getScrollBarThickness();
    y = 0;
    for (auto* row : fixRows)
    {
        const int h = row->heightForWidth (fw);
        row->setBounds (0, y, fw, h);
        y += h + 3;
    }
    fixContent.setSize (fw, juce::jmax (y, 1));
}
} // namespace mm::ui
