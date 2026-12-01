#include "ReferenceTab.h"

namespace maskmap::ui
{
    static juce::String timeText (double s)
    {
        const int t = (int) std::max (0.0, s);
        return juce::String (t / 60) + ":" + juce::String (t % 60).paddedLeft ('0', 2);
    }

    //==========================================================================
    RefSlot::RefSlot()
    {
        styleLabel (name, 14.0f, colours::text, true);
        styleLabel (detail, 12.0f, colours::textDim);
        addAndMakeVisible (name); addAndMakeVisible (detail); addAndMakeVisible (bar);
        load.setTooltip ("Choose a reference track (WAV, AIFF, FLAC or MP3). Only its frequency curve is kept, not the audio.");
        remove.setTooltip ("Remove this reference.");
        load.onClick = [this] { if (onLoad) onLoad(); };
        remove.onClick = [this] { if (onRemove) onRemove(); };
        addAndMakeVisible (load); addAndMakeVisible (remove);
        setInfo ({});
    }

    void RefSlot::setInfo (const RefInfo& i)
    {
        empty = i.progress < 0 && ! i.ready;
        name.setText (empty ? "Empty slot" : i.name, juce::dontSendNotification);
        name.setColour (juce::Label::textColourId, empty ? colours::textFaint : colours::text);
        if (i.error.isNotEmpty()) detail.setText (i.error, juce::dontSendNotification);
        else if (empty) detail.setText ("Drop an audio file here or click Load", juce::dontSendNotification);
        else if (i.ready) detail.setText ("Ready  |  " + juce::String (i.lufs, 1) + " LUFS", juce::dontSendNotification);
        else detail.setText ("Analysing... " + juce::String ((int) (i.progress * 100)) + "%", juce::dontSendNotification);
        bar.setVisible (! empty && ! i.ready);
        bar.setValue (i.progress);
        load.setButtonText (empty ? "Load..." : "Replace...");
        remove.setVisible (! empty);
        resized();
    }

    void RefSlot::paint (juce::Graphics& g)
    {
        noteRepaint();
        g.setColour (colours::panel); g.fillRect (getLocalBounds());
        g.setColour (colours::border); g.drawRect (getLocalBounds(), 1);
    }

    void RefSlot::resized()
    {
        auto a = getLocalBounds().reduced (8, 6);
        auto btns = a.removeFromRight (76);
        load.setBounds (btns.removeFromTop (24));
        btns.removeFromTop (4);
        remove.setBounds (btns.removeFromTop (22));
        a.removeFromRight (6);
        name.setBounds (a.removeFromTop (20));
        detail.setBounds (a.removeFromTop (18));
        bar.setBounds (a.removeFromTop (5));
    }

    //==========================================================================
    SectionsEditor::SectionsEditor (Callbacks c) : cb (std::move (c))
    {
        nameBox.setEditableText (true);
        nameBox.addItemList ({ "Intro", "Verse", "Pre-chorus", "Chorus", "Bridge", "Drop", "Breakdown", "Outro" }, 1);
        nameBox.setText ("Verse", juce::dontSendNotification);
        nameBox.setTooltip ("Pick a name or type your own.");
        addAndMakeVisible (nameBox);
        addBtn.onClick = [this] { if (cb.add) cb.add (nameBox.getText()); };
        suggestBtn.onClick = [this] { if (cb.suggest) cb.suggest(); };
        suggestBtn.setTooltip ("Finds big loudness changes in the captured song and adds markers there. Rename them afterwards.");
        addAndMakeVisible (addBtn); addAndMakeVisible (suggestBtn);
        styleLabel (hint, 12.0f, colours::textDim);
        hint.setText ("Markers follow your DAW's timeline. Double-click a name to rename it.", juce::dontSendNotification);
        addAndMakeVisible (hint);
        setSize (420, 300);
        timerCallback();
        startTimerHz (2);
    }

    void SectionsEditor::timerCallback()
    {
        if (cb.getResults == nullptr) return;
        if (auto r = cb.getResults())
        {
            juce::String sig;
            for (const auto& m : r->markers) sig << m.name << m.timeSec << ';';
            if (sig != signature) { signature = sig; rebuild (r->markers); }
        }
    }

    void SectionsEditor::rebuild (const std::vector<Marker>& markers)
    {
        names.clear(); times.clear(); deletes.clear();
        for (int i = 0; i < (int) markers.size(); ++i)
        {
            auto* n = names.add (new juce::Label());
            styleLabel (*n, 13.5f, markers[(size_t) i].suggested ? colours::textDim : colours::text);
            n->setText (markers[(size_t) i].name, juce::dontSendNotification);
            n->setEditable (false, true, false);
            n->onTextChange = [this, i, n] { if (cb.rename) cb.rename (i, n->getText()); };
            addAndMakeVisible (n);
            auto* t = times.add (new juce::Label());
            styleLabel (*t, 13.0f, colours::textDim);
            t->setText (timeText (markers[(size_t) i].timeSec), juce::dontSendNotification);
            addAndMakeVisible (t);
            auto* d = deletes.add (new juce::TextButton ("Delete"));
            d->onClick = [this, i] { if (cb.remove) cb.remove (i); };
            addAndMakeVisible (d);
        }
        setSize (420, juce::jlimit (200, 520, 150 + (int) markers.size() * 26));
        resized();
    }

    void SectionsEditor::paint (juce::Graphics& g) { g.fillAll (colours::panel); }

    void SectionsEditor::resized()
    {
        auto a = getLocalBounds().reduced (10);
        auto top = a.removeFromTop (26);
        addBtn.setBounds (top.removeFromRight (170));
        top.removeFromRight (6);
        nameBox.setBounds (top);
        a.removeFromTop (6);
        suggestBtn.setBounds (a.removeFromTop (24).removeFromLeft (170));
        a.removeFromTop (4);
        hint.setBounds (a.removeFromTop (18));
        a.removeFromTop (6);
        for (int i = 0; i < names.size(); ++i)
        {
            auto row = a.removeFromTop (24);
            deletes[i]->setBounds (row.removeFromRight (64).reduced (0, 1));
            times[i]->setBounds (row.removeFromRight (60));
            names[i]->setBounds (row);
            a.removeFromTop (2);
        }
    }

    //==========================================================================
    ReferenceTab::ReferenceTab()
    {
        for (int i = 0; i < 3; ++i)
        {
            slots[i].onLoad = [this, i] { chooseFile (i); };
            slots[i].onRemove = [this, i] { if (onRemoveReference) onRemoveReference (i); };
            addAndMakeVisible (slots[i]);
        }

        for (auto* b : { &liveBtn, &songBtn })
        {
            b->setClickingTogglesState (true);
            b->setRadioGroupId (3001);
            addAndMakeVisible (*b);
        }
        liveBtn.setToggleState (true, juce::dontSendNotification);
        liveBtn.setTooltip ("Live: analyses the last 10 seconds while you play.");
        songBtn.setTooltip ("Full song: shows the results of your last Capture.");
        liveBtn.onClick = [this] { if (liveBtn.getToggleState() && onLiveMode) onLiveMode (true); };
        songBtn.onClick = [this] { if (songBtn.getToggleState() && onLiveMode) onLiveMode (false); };

        captureBtn.setTooltip ("Press Capture, play the song through, then press Stop. The results cover the whole captured part.");
        captureBtn.onClick = [this] { if (onCapture) onCapture (! capturing); };
        addAndMakeVisible (captureBtn);

        sectionBox.setTooltip ("Show results for the whole song or for one section (needs a Capture and section markers).");
        sectionBox.onChange = [this] { if (onSelectSection) onSelectSection (sectionBox.getSelectedId() - 2); };
        addAndMakeVisible (sectionBox);

        sectionsBtn.setTooltip ("Add, rename or remove section markers (Intro, Verse, Chorus...).");
        sectionsBtn.onClick = [this]
        {
            juce::CallOutBox::launchAsynchronously (std::make_unique<SectionsEditor> (sectionCallbacks), sectionsBtn.getScreenBounds(), nullptr);
        };
        addAndMakeVisible (sectionsBtn);

        styleLabel (loudness, 12.5f, colours::textDim);
        loudness.setTooltip ("Both are compared at equal loudness, so the comparison is about tonal balance, not volume.");
        addAndMakeVisible (loudness);
        styleLabel (verdictsCaption, 13.0f, colours::textDim, true);
        addAndMakeVisible (verdictsCaption);

        addAndMakeVisible (overlay);
        addAndMakeVisible (bars);
        verdicts.setEmptyText ("Press play and MaskMap will tell you what it hears.");
        verdicts.onLinkClicked = [this] (int clash) { if (onShowInMaskMap) onShowInMaskMap (clash); };
        addAndMakeVisible (verdicts);
    }

    void ReferenceTab::chooseFile (int slot)
    {
        chooser = std::make_unique<juce::FileChooser> ("Choose a reference track", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this, slot] (const juce::FileChooser& fc)
                              {
                                  const auto f = fc.getResult();
                                  if (f.existsAsFile() && onLoadReference) onLoadReference (slot, f);
                              });
    }

    bool ReferenceTab::isInterestedInFileDrag (const juce::StringArray& files)
    {
        for (const auto& f : files)
            if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;mp3;ogg")) return true;
        return false;
    }

    void ReferenceTab::filesDropped (const juce::StringArray& files, int x, int y)
    {
        dragging = false;
        repaint();
        int target = -1;
        for (int i = 0; i < 3; ++i) if (slots[i].getBounds().contains (x, y)) target = i;
        for (const auto& path : files)
        {
            juce::File f (path);
            if (! f.hasFileExtension ("wav;aif;aiff;flac;mp3;ogg")) continue;
            int slot = target;
            if (slot < 0)
                for (int i = 0; i < 3 && slot < 0; ++i) if (lastRefs[(size_t) i].progress < 0 && ! lastRefs[(size_t) i].ready) slot = i;
            if (slot < 0) slot = 0;
            if (onLoadReference) onLoadReference (slot, f);
            lastRefs[(size_t) slot].progress = 0;
            target = -1;
        }
    }

    void ReferenceTab::update (const MainResults& r)
    {
        for (int i = 0; i < 3; ++i)
        {
            const auto& ri = r.refs[(size_t) i];
            const auto& li = lastRefs[(size_t) i];
            if (ri.name != li.name || std::abs (ri.progress - li.progress) > 0.005f || ri.ready != li.ready || ri.error != li.error || std::abs (ri.lufs - li.lufs) > 0.05f)
                slots[i].setInfo (ri);
        }
        lastRefs = r.refs;

        liveBtn.setToggleState (r.liveMode, juce::dontSendNotification);
        songBtn.setToggleState (! r.liveMode, juce::dontSendNotification);
        songBtn.setEnabled (r.hasCapture || r.capturing);
        capturing = r.capturing;
        captureBtn.setButtonText (r.capturing ? "Stop capture (" + timeText (r.captureSeconds) + ")" : "Capture");
        captureBtn.setColour (juce::TextButton::buttonColourId, r.capturing ? colours::over.withMultipliedBrightness (0.8f) : colours::panelLight);

        juce::String sig; for (const auto& m : r.markers) sig << m.name << ';';
        sig << r.selectedSection;
        if (sig != sectionSig)
        {
            sectionSig = sig;
            sectionBox.clear (juce::dontSendNotification);
            sectionBox.addItem ("Whole song", 1);
            for (int i = 0; i < (int) r.markers.size(); ++i) sectionBox.addItem (r.markers[(size_t) i].name + " (" + timeText (r.markers[(size_t) i].timeSec) + ")", i + 2);
            sectionBox.setSelectedId (r.selectedSection + 2, juce::dontSendNotification);
        }
        sectionBox.setEnabled (r.hasCapture && ! r.liveMode && ! r.markers.empty());

        juce::String lt;
        if (r.mixValid) lt << "Your mix: " << juce::String (r.mixLufs, 1) << " LUFS";
        if (r.hasReference) lt << (lt.isEmpty() ? "" : "   |   ") << "Reference: " << juce::String (r.refLufs, 1) << " LUFS";
        if (lt.isNotEmpty()) lt << "   (compared at equal loudness)";
        loudness.setText (lt, juce::dontSendNotification);

        juce::String cap = "What MaskMap hears, worst first";
        if (r.liveMode) cap << "  |  live, last 10 seconds";
        else if (r.selectedSection >= 0 && r.selectedSection < (int) r.markers.size()) cap << "  |  section: " << r.markers[(size_t) r.selectedSection].name;
        else if (r.hasCapture) cap << "  |  whole captured song";
        verdictsCaption.setText (cap, juce::dontSendNotification);

        overlay.setData (r);
        bars.setData (r);

        std::vector<RowList::Row> rows;
        for (const auto& v : r.verdicts)
        {
            RowList::Row row;
            row.text = v.text;
            row.subline = v.subline;
            if (v.isClash) { row.link = "Show in MaskMap"; row.id = v.clashIndex; row.dotColour = colours::hot; }
            else if (v.summaryBand >= 0) row.dotColour = severityColour (r.diff[(size_t) v.summaryBand]);
            if (v.isGood) { row.colour = colours::good; row.dotColour = colours::good; }
            if (v.isHint) { row.colour = colours::textDim; row.dotColour = colours::accent; }
            if (v.isFixed) { row.dim = true; row.tick = true; }
            rows.push_back (row);
        }
        verdicts.setRows (std::move (rows));
    }

    void ReferenceTab::paint (juce::Graphics& g)
    {
        noteRepaint();
        g.fillAll (colours::background);
        if (dragging)
        {
            g.setColour (colours::accent);
            g.drawRect (getLocalBounds().reduced (2), 2);
        }
    }

    void ReferenceTab::resized()
    {
        auto a = getLocalBounds().reduced (12, 10);
        auto slotRow = a.removeFromTop (64);
        const int sw = (slotRow.getWidth() - 16) / 3;
        for (int i = 0; i < 3; ++i) { slots[i].setBounds (slotRow.removeFromLeft (sw)); slotRow.removeFromLeft (8); }
        a.removeFromTop (8);

        auto ctl = a.removeFromTop (28);
        liveBtn.setBounds (ctl.removeFromLeft (70));
        songBtn.setBounds (ctl.removeFromLeft (90));
        ctl.removeFromLeft (8);
        captureBtn.setBounds (ctl.removeFromLeft (150));
        ctl.removeFromLeft (8);
        sectionBox.setBounds (ctl.removeFromLeft (170));
        ctl.removeFromLeft (6);
        sectionsBtn.setBounds (ctl.removeFromLeft (100));
        ctl.removeFromLeft (10);
        loudness.setBounds (ctl);
        a.removeFromTop (8);

        auto graphs = a.removeFromTop (juce::jmax (180, (int) (a.getHeight() * 0.48f)));
        bars.setBounds (graphs.removeFromRight (juce::jmax (260, graphs.getWidth() * 36 / 100)));
        graphs.removeFromRight (8);
        overlay.setBounds (graphs);
        a.removeFromTop (8);
        verdictsCaption.setBounds (a.removeFromTop (20));
        verdicts.setBounds (a);
    }
}
