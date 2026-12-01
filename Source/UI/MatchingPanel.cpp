#include "MatchingPanel.h"
#include "../Engine/Analysis.h"

namespace maskmap::ui
{
    MatchingPanel::MatchingPanel()
    {
        styleLabel (title, 16.0f, colours::text, true);
        title.setText ("Matching", juce::dontSendNotification);
        styleLabel (reason, 12.0f, colours::textDim);
        reason.setJustificationType (juce::Justification::topLeft);
        styleLabel (status, 13.0f, colours::text);
        status.setJustificationType (juce::Justification::topLeft);
        styleLabel (score, 13.0f, colours::text, true);
        styleLabel (barsCaption, 11.5f, colours::textDim);
        barsCaption.setText ("Bands vs reference (box = where it started, bar = now)", juce::dontSendNotification);
        styleLabel (chartCaption, 11.5f, colours::textDim);
        chartCaption.setText ("How close, per round", juce::dontSendNotification);
        for (auto* l : { &title, &reason, &status, &score, &barsCaption, &chartCaption }) addAndMakeVisible (*l);

        applyBtn.setColour (juce::TextButton::buttonColourId, colours::accent.withMultipliedBrightness (0.85f));
        applyBtn.setTooltip ("Nudges your tracks with tiny EQ changes, round by round while the song plays, until the mix matches the reference and clashes are gone.");
        balanceBtn.setTooltip ("Changes only each track's volume (no EQ) to get the balance as close to the reference as volume alone can.");
        applyBtn.onClick = [this] { if (onStartStop) onStartStop (MatchKind::eq); };
        balanceBtn.onClick = [this] { if (onStartStop) onStartStop (MatchKind::volume); };
        addAndMakeVisible (applyBtn);
        addAndMakeVisible (balanceBtn);

        addAndMakeVisible (progress);
        addAndMakeVisible (bars);
        addAndMakeVisible (chart);

        for (auto* b : { &tabTracks, &tabLog })
        {
            b->setClickingTogglesState (true);
            b->setRadioGroupId (2001);
            addAndMakeVisible (*b);
        }
        tabTracks.setToggleState (true, juce::dontSendNotification);
        tabTracks.onClick = [this] { tracksList.setVisible (tabTracks.getToggleState()); logList.setVisible (! tabTracks.getToggleState()); };
        tabLog.onClick = tabTracks.onClick;
        tracksList.setEmptyText ("Tracks MaskMap changes will be listed here, with their EQ curves.");
        logList.setEmptyText ("Each round's changes will be listed here.");
        addAndMakeVisible (tracksList);
        addChildComponent (logList);

        for (auto* b : { &beforeBtn, &afterBtn })
        {
            b->setClickingTogglesState (true);
            b->setRadioGroupId (2002);
            addAndMakeVisible (*b);
        }
        afterBtn.setToggleState (true, juce::dontSendNotification);
        beforeBtn.setTooltip ("Hear the mix without MaskMap's changes, at the same loudness, so louder doesn't fool you.");
        afterBtn.setTooltip ("Hear the mix with MaskMap's changes.");
        beforeBtn.onClick = [this] { if (beforeBtn.getToggleState() && onCompare) onCompare (true); };
        afterBtn.onClick = [this] { if (afterBtn.getToggleState() && onCompare) onCompare (false); };

        backBtn.setTooltip ("Return to exactly the settings from the previous round.");
        undoFixesBtn.setTooltip ("Smoothly return every track's EQ to untouched.");
        undoVolBtn.setTooltip ("Smoothly return every track's volume to untouched.");
        backBtn.onClick = [this] { if (onBackOneRound) onBackOneRound(); };
        undoFixesBtn.onClick = [this] { if (onUndo) onUndo (MatchKind::eq); };
        undoVolBtn.onClick = [this] { if (onUndo) onUndo (MatchKind::volume); };
        for (auto* b : { &backBtn, &undoFixesBtn, &undoVolBtn }) addAndMakeVisible (*b);
    }

    void MatchingPanel::update (const MainResults& r)
    {
        const auto& m = r.match;
        running = m.running;
        runningKind = m.kind;

        const bool eqRunning = m.running && m.kind == MatchKind::eq;
        const bool volRunning = m.running && m.kind == MatchKind::volume;
        applyBtn.setButtonText (eqRunning ? "Stop" : (m.hasEqFixes && ! m.running ? "Apply recommended fixes (continue)" : "Apply recommended fixes"));
        balanceBtn.setButtonText (volRunning ? "Stop" : "Balance volumes");
        applyBtn.setEnabled (eqRunning || (! m.running && r.canApply));
        balanceBtn.setEnabled (volRunning || (! m.running && r.canBalance));

        juce::StringArray why;
        if (! m.running && ! r.canApply && r.applyReason.isNotEmpty()) why.add ("Apply: " + r.applyReason);
        if (! m.running && ! r.canBalance && r.balanceReason.isNotEmpty()) why.add ("Balance volumes: " + r.balanceReason);
        reason.setText (why.joinIntoString ("\n"), juce::dontSendNotification);

        juce::String st;
        if (m.running)
            st = m.paused ? "Paused. Press play to continue."
                          : "Round " + juce::String (m.round + 1) + " of up to " + juce::String (m.maxRounds) + "  |  next round in " + juce::String ((int) std::ceil (m.secondsToNext)) + " s";
        else if (m.finished)
            st = m.stopMessage;
        status.setText (st, juce::dontSendNotification);

        if (m.running || m.finished)
        {
            score.setText ("Match: " + juce::String ((int) std::round (m.scoreStart)) + "% " + juce::String (juce::CharPointer_UTF8 ("\xe2\x86\x92")) + " "
                           + juce::String ((int) std::round (m.scoreNow)) + "%   (round " + juce::String (m.round) + ")", juce::dontSendNotification);
            progress.setValue (m.scoreNow / 100.0f);
        }
        else
        {
            score.setText ("Match: -", juce::dontSendNotification);
            progress.setValue (0);
        }

        bars.setData (m, r.hasReference, r.diff);
        chart.setData (m.scoreHistory);

        std::vector<RowList::Row> trackRows;
        for (int i = 0; i < (int) r.tracks.size(); ++i)
        {
            const auto& t = r.tracks[(size_t) i];
            if (! t.alive || t.fix.isEmpty()) continue;
            RowList::Row row;
            row.text = t.name.isNotEmpty() ? t.name : juce::String ("Unnamed track");
            row.subline = t.fix.describe ([&r] (const juce::String& uuid)
            {
                for (const auto& o : r.tracks) if (o.uuid == uuid) return o.name;
                return juce::String ("another track");
            }).joinIntoString (", ");
            row.dotColour = trackColour (t, i);
            row.highlight = t.changedLastRound && m.running;
            row.curve = t.fix;
            trackRows.push_back (row);
        }
        tracksList.setRows (std::move (trackRows));

        std::vector<RowList::Row> logRows;
        for (const auto& line : m.log) { RowList::Row row; row.text = line; logRows.push_back (row); }
        logList.setRows (std::move (logRows));

        const bool anyFix = m.hasEqFixes || m.hasVolumeFixes;
        beforeBtn.setEnabled (anyFix && ! m.running);
        afterBtn.setEnabled (anyFix && ! m.running);
        if (! r.compareBefore) afterBtn.setToggleState (true, juce::dontSendNotification);
        else beforeBtn.setToggleState (true, juce::dontSendNotification);
        backBtn.setEnabled (m.canBackRound);
        undoFixesBtn.setEnabled (m.hasEqFixes);
        undoVolBtn.setEnabled (m.hasVolumeFixes);
    }

    void MatchingPanel::paint (juce::Graphics& g)
    {
        noteRepaint();
        g.fillAll (colours::panel);
        g.setColour (colours::border);
        g.drawVerticalLine (0, 0, (float) getHeight());
    }

    void MatchingPanel::resized()
    {
        auto a = getLocalBounds().reduced (12, 10).withTrimmedLeft (2);
        title.setBounds (a.removeFromTop (22));
        a.removeFromTop (6);
        applyBtn.setBounds (a.removeFromTop (44));
        a.removeFromTop (6);
        balanceBtn.setBounds (a.removeFromTop (32));
        a.removeFromTop (4);
        reason.setBounds (a.removeFromTop (reason.getText().isEmpty() ? 0 : 34));
        status.setBounds (a.removeFromTop (34));
        score.setBounds (a.removeFromTop (18));
        progress.setBounds (a.removeFromTop (6));
        a.removeFromTop (8);
        barsCaption.setBounds (a.removeFromTop (14));
        bars.setBounds (a.removeFromTop (juce::jlimit (90, 140, a.getHeight() / 4)));
        a.removeFromTop (6);
        chartCaption.setBounds (a.removeFromTop (14));
        chart.setBounds (a.removeFromTop (juce::jlimit (50, 80, a.getHeight() / 6)));
        a.removeFromTop (8);

        auto bottom = a.removeFromBottom (64);
        auto row1 = bottom.removeFromTop (28);
        const int hw = row1.getWidth() / 2;
        beforeBtn.setBounds (row1.removeFromLeft (hw).withTrimmedRight (1));
        afterBtn.setBounds (row1);
        bottom.removeFromTop (6);
        const int tw = bottom.getWidth() / 3;
        backBtn.setBounds (bottom.removeFromLeft (tw).withTrimmedRight (3));
        undoFixesBtn.setBounds (bottom.removeFromLeft (tw).withTrimmedRight (3));
        undoVolBtn.setBounds (bottom);

        a.removeFromBottom (6);
        auto tabs = a.removeFromTop (24);
        tabTracks.setBounds (tabs.removeFromLeft (tabs.getWidth() / 2));
        tabLog.setBounds (tabs);
        tracksList.setBounds (a);
        logList.setBounds (a);
    }
}
