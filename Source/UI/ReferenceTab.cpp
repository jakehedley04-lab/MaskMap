#include "ReferenceTab.h"

namespace mm::ui
{
static void drawSharesBox (juce::Graphics& g, juce::Rectangle<float> area, juce::Point<float> anchor, const juce::String& title,
                           const std::vector<std::pair<int, float>>& shares, const Snapshot& snap)
{
    const int rows = (int) juce::jmin ((size_t) 5, shares.size());
    const float w = 230.0f, h = 24.0f + rows * 17.0f + (rows == 0 ? 17.0f : 0.0f);
    juce::Rectangle<float> box (anchor.x + 12, anchor.y, w, h);
    if (box.getRight() > area.getRight()) box.setX (anchor.x - w - 12);
    box = box.constrainedWithin (area);
    g.setColour (juce::Colour (0xf0262a33));
    g.fillRoundedRectangle (box, 5.0f);
    g.setColour (colours::outline);
    g.drawRoundedRectangle (box, 5.0f, 1.0f);
    auto r = box.reduced (8, 5);
    g.setColour (colours::text);
    g.setFont (font (12.5f, true));
    g.drawText (title, r.removeFromTop (17), juce::Justification::centredLeft);
    g.setFont (font (12.0f));
    if (rows == 0)
    {
        g.setColour (colours::textDim);
        g.drawText (snap.tracks.empty() ? "No Send tracks connected" : "No track energy here", r.removeFromTop (17), juce::Justification::centredLeft);
    }
    for (int i = 0; i < rows; ++i)
    {
        const auto& [t, share] = shares[(size_t) i];
        auto line = r.removeFromTop (17);
        const auto& track = snap.tracks[(size_t) t];
        g.setColour (track.colour);
        g.fillRoundedRectangle (line.removeFromLeft (10).withSizeKeepingCentre (9, 9), 2.0f);
        line.removeFromLeft (6);
        auto bar = line.removeFromRight (70);
        g.setColour (colours::text);
        g.drawText (displayName (track), line, juce::Justification::centredLeft);
        g.setColour (track.colour.withAlpha (0.7f));
        g.fillRect (bar.withWidth (bar.getWidth() * share * 0.6f).withSizeKeepingCentre (bar.getWidth() * share * 0.6f, 6).withX (bar.getX()));
        g.setColour (colours::textDim);
        g.drawText (juce::String (juce::roundToInt (share * 100)) + "%", bar, juce::Justification::centredRight);
    }
}

// ============================================================================ OverlayGraph
float OverlayGraph::xForBand (double band) const
{
    auto p = plot();
    return p.getX() + (float) (band / (kNumBands - 1)) * p.getWidth();
}

void OverlayGraph::paint (juce::Graphics& g)
{
    g.fillAll (colours::panel);
    auto p = plot();
    const auto& snap = *ctx.snap;
    const bool haveRef = snap.hasReference;
    const bool haveMix = result.valid && result.mix != nullptr && result.mix->valid;

    auto smooth = [] (const BandArray& a)
    {
        BandArray o = a;
        for (int b = 1; b < kNumBands - 1; ++b)
            o[(size_t) b] = 0.25f * a[(size_t) (b - 1)] + 0.5f * a[(size_t) b] + 0.25f * a[(size_t) (b + 1)];
        return o;
    };
    BandArray ref {}, mix {};
    if (haveRef) ref = smooth (snap.reference.db);
    if (haveMix) mix = smooth (result.mix->db);

    float lo = 1e9f, hi = -1e9f;
    for (int b = 1; b < kNumBands; ++b)
    {
        if (haveRef) { lo = juce::jmin (lo, ref[(size_t) b]); hi = juce::jmax (hi, ref[(size_t) b]); }
        if (haveMix) { lo = juce::jmin (lo, mix[(size_t) b]); hi = juce::jmax (hi, mix[(size_t) b]); }
    }
    if (lo > hi) { lo = -40; hi = 0; }
    const float mid = (lo + hi) * 0.5f, span = juce::jmax (30.0f, hi - lo + 8.0f);
    lo = mid - span * 0.5f;
    hi = mid + span * 0.5f;
    auto yFor = [&] (float db) { return p.getBottom() - (db - lo) / (hi - lo) * p.getHeight(); };

    g.setFont (font (10.5f));
    for (int b : { 2, 5, 8, 11, 14, 17, 20, 23, 26, 29 })
    {
        const float x = xForBand (b);
        g.setColour (colours::outline.withAlpha (0.45f));
        g.drawVerticalLine ((int) x, p.getY(), p.getBottom());
        g.setColour (colours::textDim);
        g.drawText (formatFrequency (bandCentres()[(size_t) b]).replace (" ", ""), juce::Rectangle<float> (x - 24, p.getBottom() + 2, 48, 12), juce::Justification::centred);
    }
    for (int k = (int) std::ceil (lo / 10.0f) * 10; k <= hi; k += 10)
    {
        const float y = yFor ((float) k);
        g.setColour (colours::outline.withAlpha (0.35f));
        g.drawHorizontalLine ((int) y, p.getX(), p.getRight());
        g.setColour (colours::textDim);
        g.drawText (juce::String (k), juce::Rectangle<float> (2, y - 7, 28, 14), juce::Justification::centredRight);
    }

    if (haveRef && haveMix)
    {
        for (int b = 0; b < kNumBands - 1; ++b)
        {
            juce::Path quad;
            quad.startNewSubPath (xForBand (b), yFor (ref[(size_t) b]));
            quad.lineTo (xForBand (b + 1), yFor (ref[(size_t) (b + 1)]));
            quad.lineTo (xForBand (b + 1), yFor (mix[(size_t) (b + 1)]));
            quad.lineTo (xForBand (b), yFor (mix[(size_t) b]));
            quad.closeSubPath();
            const float d = (mix[(size_t) b] - ref[(size_t) b] + mix[(size_t) (b + 1)] - ref[(size_t) (b + 1)]) * 0.5f;
            const float a = juce::jlimit (0.12f, 0.55f, std::abs (d) / 10.0f);
            g.setColour ((d > 0 ? colours::over : colours::under).withAlpha (a));
            g.fillPath (quad);
        }
    }

    auto line = [&] (const BandArray& v, juce::Colour c, float thick)
    {
        juce::Path path;
        for (int b = 0; b < kNumBands; ++b)
        {
            const auto pt = juce::Point<float> (xForBand (b), yFor (v[(size_t) b]));
            if (b == 0) path.startNewSubPath (pt);
            else path.lineTo (pt);
        }
        g.setColour (c);
        g.strokePath (path, juce::PathStrokeType (thick, juce::PathStrokeType::curved));
    };
    if (haveRef) line (ref, colours::reference, 2.0f);
    if (haveMix) line (mix, colours::mix, 2.2f);

    // legend
    auto legend = p.removeFromTop (16).removeFromRight (330);
    g.setFont (font (11.5f));
    auto key = [&] (juce::Colour c, const juce::String& t, int w)
    {
        auto a = legend.removeFromLeft ((float) w);
        g.setColour (c);
        g.fillRect (a.removeFromLeft (14).withSizeKeepingCentre (14, 3));
        a.removeFromLeft (4);
        g.setColour (colours::textDim);
        g.drawText (t, a, juce::Justification::centredLeft);
    };
    key (colours::reference, "Reference", 90);
    key (colours::mix, "Your mix", 80);
    key (colours::over.withAlpha (0.6f), "Too much", 80);
    key (colours::under.withAlpha (0.8f), "Too little", 80);

    if (! haveRef || ! haveMix)
    {
        g.setColour (colours::textDim);
        g.setFont (font (14.0f));
        juce::String msg;
        if (! haveRef) msg = "Load a reference track (drag a file in, or press Load reference...) to compare against.";
        if (! haveMix) msg << (msg.isEmpty() ? "" : "\n")
                           << (snap.liveMode ? "Play your song: the master bus analysis appears here."
                                             : (snap.capturing ? "Capturing... play the song through, then press Stop."
                                                               : "Press Capture, play the song through, then press Stop."));
        g.drawFittedText (msg, getLocalBounds().reduced (40), juce::Justification::centred, 3);
    }

    if (hoverBand >= 0)
    {
        const float x = xForBand (hoverBand);
        g.setColour (colours::text.withAlpha (0.4f));
        g.drawVerticalLine ((int) x, plot().getY(), plot().getBottom());
        juce::String title = formatFrequency (bandCentres()[(size_t) hoverBand]);
        if (haveRef && haveMix)
        {
            const float d = result.bandDiff[(size_t) hoverBand];
            title << ": " << (d >= 0 ? "+" : "") << juce::String (d, 1) << " dB vs reference";
        }
        const auto& shares = result.out != nullptr ? result.out->bandShares[(size_t) hoverBand] : ctx.snap->out.bandShares[(size_t) hoverBand];
        drawSharesBox (g, getLocalBounds().toFloat(), { x, plot().getY() + 20 }, title, shares, snap);
    }
}

void OverlayGraph::mouseMove (const juce::MouseEvent& e)
{
    auto p = plot();
    const int b = juce::roundToInt ((e.position.x - p.getX()) / p.getWidth() * (kNumBands - 1));
    hoverBand = p.contains (e.position) ? juce::jlimit (0, kNumBands - 1, b) : -1;
    repaint();
}

// ============================================================================ BandBars
void BandBars::paint (juce::Graphics& g)
{
    g.fillAll (colours::panel);
    auto r = getLocalBounds().toFloat().reduced (10, 8);
    const auto& snap = *ctx.snap;
    const bool ok = snap.hasReference && result.valid;
    const float colW = r.getWidth() / kNumSummaryBands;
    auto barArea = r.withTrimmedTop (18).withTrimmedBottom (36);
    const float zeroY = barArea.getCentreY();

    g.setColour (colours::outline);
    g.drawHorizontalLine ((int) zeroY, r.getX(), r.getRight());
    for (int s = 0; s < kNumSummaryBands; ++s)
    {
        auto col = juce::Rectangle<float> (r.getX() + s * colW, r.getY(), colW, r.getHeight()).reduced (6, 0);
        if (s == hover)
        {
            g.setColour (colours::panelLight);
            g.fillRoundedRectangle (col, 4.0f);
        }
        const auto& info = summaryBands()[(size_t) s];
        g.setColour (colours::text);
        g.setFont (font (12.5f, true));
        g.drawText (info.name, col.withHeight (16), juce::Justification::centred);
        g.setFont (font (10.5f));
        g.setColour (colours::textDim);
        g.drawText (formatRange (info.lo, info.hi), col.withTrimmedTop (col.getHeight() - 14), juce::Justification::centred);
        if (! ok)
            continue;
        const float d = result.diff[(size_t) s];
        const auto sev = severityFor (d);
        const float hNorm = juce::jlimit (-1.0f, 1.0f, d / 12.0f);
        auto bar = juce::Rectangle<float> (col.getCentreX() - col.getWidth() * 0.22f, zeroY, col.getWidth() * 0.44f, std::abs (hNorm) * barArea.getHeight() * 0.5f);
        if (d > 0) bar.setY (zeroY - bar.getHeight());
        g.setColour (severityColour (sev));
        g.fillRoundedRectangle (bar, 3.0f);
        g.setFont (font (11.5f, true));
        g.drawText ((d >= 0 ? "+" : "") + juce::String (d, 1) + " dB", col.withY (barArea.getBottom()).withHeight (14), juce::Justification::centred);
        g.setFont (font (10.5f));
        g.setColour (colours::textDim);
        g.drawText (severityWord (sev, d > 0), col.withY (barArea.getBottom() + 12).withHeight (12), juce::Justification::centred);
    }
    if (! ok)
    {
        g.setColour (colours::textDim);
        g.setFont (font (13.0f));
        g.drawText ("Band-by-band comparison appears once there's a reference and some mix audio.", barArea, juce::Justification::centred);
    }
    if (hover >= 0)
    {
        const auto& shares = result.out != nullptr ? result.out->summaryShares[(size_t) hover] : snap.out.summaryShares[(size_t) hover];
        juce::String title = juce::String (summaryBands()[(size_t) hover].name) + ": who's making it";
        drawSharesBox (g, getLocalBounds().toFloat(), { r.getX() + (hover + 0.5f) * colW, r.getY() + 10 }, title, shares, snap);
    }
}

void BandBars::mouseMove (const juce::MouseEvent& e)
{
    auto r = getLocalBounds().toFloat().reduced (10, 8);
    const int s = (int) ((e.position.x - r.getX()) / (r.getWidth() / kNumSummaryBands));
    hover = juce::isPositiveAndBelow (s, kNumSummaryBands) ? s : -1;
    repaint();
}

// ============================================================================ VerdictList
VerdictList::Row::Row (MainContext& c, const Verdict& v) : ctx (c), verdict (v)
{
    addChildComponent (showButton);
    addChildComponent (recButton);
    showButton.onClick = [this] { if (ctx.showRegion) ctx.showRegion (verdict.regionKey); };
    recButton.onClick = [this]
    {
        if (auto* f = ctx.findFix (verdict.fixKey))
            ctx.recommend (ctx.trackKeysForFix (*f));
    };
    refresh();
}

void VerdictList::Row::refresh()
{
    showButton.setVisible (verdict.regionKey.isNotEmpty() && ! verdict.fixed);
    const FixItem* f = ctx.findFix (verdict.fixKey);
    const bool hasMoves = f != nullptr && ! f->moves.empty() && ! verdict.fixed;
    recButton.setVisible (hasMoves);
    if (hasMoves)
    {
        auto keys = ctx.trackKeysForFix (*f);
        juce::String why;
        const bool can = ctx.canRecommend (keys, why);
        recButton.setEnabled (can);
        recButton.setTooltip (can ? "Recommended EQ:\n" + ctx.previewFor (keys) : why);
    }
}

int VerdictList::Row::heightForWidth (int w) const
{
    const float textW = (float) w - 4.0f - 5.0f - 24.0f - 4.0f;
    juce::AttributedString a;
    a.append (verdict.headline, font (14.5f, true), colours::text);
    juce::TextLayout t1;
    t1.createLayout (a, textW);
    juce::AttributedString b;
    b.append (verdict.practical, font (12.5f), colours::textDim);
    juce::TextLayout t2;
    t2.createLayout (b, textW);
    const bool buttons = showButton.isVisible() || recButton.isVisible();
    return (int) (t1.getHeight() + t2.getHeight()) + 26 + (buttons ? 32 : 0);
}

void VerdictList::Row::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (2, 3);
    g.setColour (colours::panelLight.withAlpha (verdict.fixed ? 0.4f : 1.0f));
    g.fillRoundedRectangle (r, 6.0f);
    auto stripe = verdict.positive ? colours::good : (verdict.fixed ? colours::textDim : severityColour (verdict.severity));
    g.setColour (stripe);
    g.fillRoundedRectangle (r.removeFromLeft (5), 2.0f);
    auto text = r.reduced (12, 7);
    juce::AttributedString a;
    a.append ((verdict.fixed ? juce::String (juce::CharPointer_UTF8 ("\xe2\x9c\x93 Fixed: ")) : juce::String()) + verdict.headline,
              font (14.5f, true), verdict.fixed ? colours::textDim : colours::text);
    juce::TextLayout t1;
    t1.createLayout (a, text.getWidth());
    t1.draw (g, text.removeFromTop (t1.getHeight()));
    text.removeFromTop (4);
    juce::AttributedString b;
    b.append (verdict.practical, font (12.5f), colours::textDim);
    juce::TextLayout t2;
    t2.createLayout (b, text.getWidth());
    t2.draw (g, text.removeFromTop (t2.getHeight()));
}

void VerdictList::Row::resized()
{
    auto r = getLocalBounds().reduced (17, 6).removeFromBottom (24);
    if (recButton.isVisible())
        recButton.setBounds (r.removeFromRight (120));
    r.removeFromRight (6);
    if (showButton.isVisible())
        showButton.setBounds (r.removeFromRight (130));
}

VerdictList::VerdictList (MainContext& c) : ctx (c)
{
    viewport.setViewedComponent (&content, false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);
    hint.setText (phrases::noSendsHint(), juce::dontSendNotification);
    hint.setFont (font (12.5f));
    hint.setColour (juce::Label::textColourId, colours::accent);
    addChildComponent (hint);
    empty.setFont (font (13.5f));
    empty.setColour (juce::Label::textColourId, colours::textDim);
    empty.setJustificationType (juce::Justification::centred);
    addChildComponent (empty);
}

void VerdictList::setVerdicts (const std::vector<Verdict>& v, bool showHint, const juce::String& emptyText)
{
    juce::StringArray keys;
    for (auto& x : v)
        keys.add (x.key + (x.fixed ? "#f" : "") + x.headline);
    if (keys != lastKeys)
    {
        lastKeys = keys;
        rows.clear();
        for (auto& x : v)
            content.addAndMakeVisible (rows.add (new Row (ctx, x)));
    }
    else
        for (auto* r : rows)
            r->refresh();
    hint.setVisible (showHint);
    empty.setText (emptyText, juce::dontSendNotification);
    empty.setVisible (v.empty());
    resized();
}

void VerdictList::refreshButtons()
{
    for (auto* r : rows)
        r->refresh();
}

void VerdictList::paint (juce::Graphics& g)
{
    g.fillAll (colours::panel);
}

void VerdictList::resized()
{
    auto r = getLocalBounds().reduced (6);
    if (hint.isVisible())
        hint.setBounds (r.removeFromBottom (36));
    viewport.setBounds (r);
    empty.setBounds (r);
    const int w = r.getWidth() - viewport.getScrollBarThickness();
    int y = 0;
    for (auto* row : rows)
    {
        const int h = row->heightForWidth (w);
        row->setBounds (0, y, w, h);
        y += h + 4;
    }
    content.setSize (w, juce::jmax (y, 10));
}

// ============================================================================ ReferenceTab
ReferenceTab::ReferenceTab (MainContext& c) : ctx (c), proc (c.proc), overlay (c), bars (c), verdicts (c)
{
    loadButton.setTooltip ("Load up to 3 reference tracks (WAV, AIFF, FLAC or MP3). With more than one, their curves are averaged.");
    loadButton.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Choose a reference track", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.mp3");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems,
                              [this] (const juce::FileChooser& fc)
                              {
                                  juce::StringArray paths;
                                  for (auto& f : fc.getResults())
                                      paths.add (f.getFullPathName());
                                  loadFiles (paths);
                              });
    };
    addAndMakeVisible (loadButton);
    for (int i = 0; i < 3; ++i)
    {
        refNames[(size_t) i].setFont (font (12.5f));
        addChildComponent (refNames[(size_t) i]);
        refRemove[(size_t) i].setButtonText ("x");
        refRemove[(size_t) i].setTooltip ("Remove this reference");
        refRemove[(size_t) i].onClick = [this, i] { proc.removeReference (i); refreshReferences(); };
        addChildComponent (refRemove[(size_t) i]);
    }
    refInfo.setFont (font (12.0f));
    refInfo.setColour (juce::Label::textColourId, colours::textDim);
    addAndMakeVisible (refInfo);
    addChildComponent (progressBar);

    for (auto* b : { &liveButton, &songButton })
    {
        styleToggleButton (*b, colours::accent);
        addAndMakeVisible (b);
    }
    liveButton.setTooltip ("Live: a rolling 10-second view of whatever is playing.");
    songButton.setTooltip ("Full song: press Capture, play the song through, press Stop.");
    liveButton.onClick = [this] { proc.setLiveMode (true); };
    songButton.onClick = [this] { proc.setLiveMode (false); };
    styleToggleButton (captureButton, colours::over);
    captureButton.onClick = [this]
    {
        if (auto* e = proc.getMainEngine())
        {
            if (e->isCapturing()) e->stopCapture();
            else e->startCapture();
        }
    };
    addAndMakeVisible (captureButton);

    statusInfo.setFont (font (12.5f));
    statusInfo.setColour (juce::Label::textColourId, colours::textDim);
    addAndMakeVisible (statusInfo);
    lufsInfo.setFont (font (12.5f));
    lufsInfo.setJustificationType (juce::Justification::centredRight);
    lufsInfo.setColour (juce::Label::textColourId, colours::textDim);
    addAndMakeVisible (lufsInfo);

    markerName.setTextToShowWhenEmpty ("Marker name (e.g. Chorus)", colours::textDim);
    addAndMakeVisible (markerName);
    addMarkerButton.setTooltip ("Drop a section marker at the current playback position.");
    addMarkerButton.onClick = [this]
    {
        const double t = proc.getMainEngine() != nullptr ? proc.getMainEngine()->getCurrentHostTime() : 0.0;
        auto name = markerName.getText().trim();
        if (name.isEmpty()) name = "Section " + juce::String ((int) proc.getMarkers().size() + 1);
        proc.addMarker (name, t);
        markerName.clear();
        refreshSections();
    };
    addAndMakeVisible (addMarkerButton);
    markerBox.setTextWhenNothingSelected ("Markers");
    addAndMakeVisible (markerBox);
    removeMarkerButton.onClick = [this]
    {
        const int idx = markerBox.getSelectedId() - 1;
        if (idx >= 0)
            proc.removeMarker (idx);
        refreshSections();
    };
    addAndMakeVisible (removeMarkerButton);
    sectionLabel.setFont (font (12.5f));
    sectionLabel.setColour (juce::Label::textColourId, colours::textDim);
    addAndMakeVisible (sectionLabel);
    sectionBox.onChange = [this] { snapshotChanged(); };
    addAndMakeVisible (sectionBox);

    addAndMakeVisible (overlay);
    addAndMakeVisible (bars);
    addAndMakeVisible (verdicts);
    refreshReferences();
    refreshSections();
    startTimerHz (10);
}

bool ReferenceTab::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;mp3"))
            return true;
    return false;
}

void ReferenceTab::filesDropped (const juce::StringArray& files, int, int)
{
    dragOver = false;
    loadFiles (files);
    repaint();
}

void ReferenceTab::loadFiles (const juce::StringArray& files)
{
    for (auto& f : files)
        if (juce::File (f).existsAsFile() && pendingFiles.size() < 3)
            pendingFiles.push (juce::File (f));
}

void ReferenceTab::refreshReferences()
{
    auto refs = proc.getReferences();
    for (int i = 0; i < 3; ++i)
    {
        const bool has = i < (int) refs.size();
        refNames[(size_t) i].setVisible (has);
        refRemove[(size_t) i].setVisible (has);
        if (has)
        {
            refNames[(size_t) i].setText (refs[(size_t) i].name, juce::dontSendNotification);
            refNames[(size_t) i].setTooltip (refs[(size_t) i].name + ": " + juce::String (refs[(size_t) i].curve.lufs, 1) + " LUFS, "
                                             + juce::String ((int) refs[(size_t) i].curve.seconds) + " s analysed");
        }
    }
    refInfo.setText (refs.empty() ? "No reference loaded. Drop a file here."
                                  : (refs.size() > 1 ? "Averaging " + juce::String ((int) refs.size()) + " references" : juce::String()),
                     juce::dontSendNotification);
    lastRefCount = (int) refs.size();
    resized();
}

void ReferenceTab::refreshSections()
{
    auto ms = proc.getMarkers();
    markerBox.clear (juce::dontSendNotification);
    for (int i = 0; i < (int) ms.size(); ++i)
    {
        const int secs = (int) ms[(size_t) i].time;
        markerBox.addItem (ms[(size_t) i].name + " @ " + juce::String (secs / 60) + ":" + juce::String (secs % 60).paddedLeft ('0', 2), i + 1);
    }
    removeMarkerButton.setEnabled (! ms.empty());

    const auto& snap = *ctx.snap;
    const int keep = sectionBox.getSelectedId();
    sectionBox.clear (juce::dontSendNotification);
    sectionBox.addItem (snap.liveMode ? "Last 10 seconds" : "Whole capture", 1);
    for (int i = 0; i < (int) snap.sectionResults.size(); ++i)
        sectionBox.addItem (snap.sectionResults[(size_t) i].section.name, i + 2);
    sectionBox.setSelectedId (keep > 0 && keep <= (int) snap.sectionResults.size() + 1 ? keep : 1, juce::dontSendNotification);
    lastSectionCount = (int) snap.sectionResults.size();
}

DisplayedResult ReferenceTab::currentResult() const
{
    DisplayedResult r;
    const auto& snap = *ctx.snap;
    const int idx = sectionBox.getSelectedId() - 2;
    if (idx >= 0 && idx < (int) snap.sectionResults.size())
    {
        const auto& s = snap.sectionResults[(size_t) idx];
        r.mix = &s.mix;
        r.diff = s.diff;
        for (int b = 0; b < kNumBands; ++b)
            r.bandDiff[(size_t) b] = s.mix.db[(size_t) b] - snap.reference.db[(size_t) b];
        r.out = &s.out;
        r.valid = s.mix.valid;
        return r;
    }
    r.mix = &snap.mix;
    r.diff = snap.diff;
    r.bandDiff = snap.bandDiff;
    r.out = &snap.out;
    r.valid = snap.mix.valid;
    return r;
}

void ReferenceTab::snapshotChanged()
{
    const auto& snap = *ctx.snap;
    if ((int) snap.sectionResults.size() != lastSectionCount)
        refreshSections();
    const auto res = currentResult();
    overlay.setResult (res);
    bars.setResult (res);

    juce::String emptyText;
    if (! snap.hasReference && snap.tracks.size() < 2)
        emptyText = "Load a reference to get tonal-balance advice. With MaskMap in Send mode on two or more tracks you'll also see clashes here.";
    else if (! res.valid && snap.tracks.empty())
        emptyText = snap.liveMode ? "Play your song to see the verdicts." : "Press Capture, play the song, then press Stop.";
    else
        emptyText = "Nothing to report yet.";
    verdicts.setVerdicts (res.out != nullptr ? res.out->verdicts : std::vector<Verdict>(), snap.tracks.empty(), emptyText);
}

void ReferenceTab::timerCallback()
{
    auto& loader = proc.getLoader();
    if (! loader.isBusy() && ! pendingFiles.empty())
    {
        loader.start (pendingFiles.front());
        pendingFiles.pop();
    }
    progress = loader.getProgress();
    const bool busy = loader.isBusy() || ! pendingFiles.empty();
    if (progressBar.isVisible() != busy)
    {
        progressBar.setVisible (busy);
        resized();
    }
    if (busy)
        progressBar.setTextToDisplay ("Analysing " + loader.getCurrentName() + "...");
    const auto err = proc.takeLoaderError();
    if (err.isNotEmpty())
        juce::AlertWindow::showAsync (juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::WarningIcon)
                                          .withTitle ("Couldn't load reference").withMessage (err).withButton ("OK").withAssociatedComponent (this), nullptr);
    if ((int) proc.getReferences().size() != lastRefCount)
        refreshReferences();

    const auto& snap = *ctx.snap;
    const bool live = proc.getLiveMode();
    liveButton.setToggleState (live, juce::dontSendNotification);
    songButton.setToggleState (! live, juce::dontSendNotification);
    captureButton.setEnabled (! live);
    const bool capturing = proc.getMainEngine() != nullptr && proc.getMainEngine()->isCapturing();
    captureButton.setButtonText (capturing ? "Stop" : "Capture");
    captureButton.setToggleState (capturing, juce::dontSendNotification);
    juce::String status;
    if (live) status = "Live: last 10 seconds, updating 4x a second";
    else if (capturing) status = "Capturing: " + juce::String ((int) snap.captureSeconds) + " s so far";
    else if (snap.haveCapture) status = "Captured " + juce::String ((int) snap.captureSeconds) + " s";
    else status = "Full song: press Capture and play the song";
    status << "   |   " << (snap.tracks.empty() ? juce::String ("No Send tracks") : juce::String ((int) snap.tracks.size()) + " Send tracks");
    statusInfo.setText (status, juce::dontSendNotification);
    lufsInfo.setText (snap.mix.valid ? "Mix: " + juce::String (snap.integratedLufs, 1) + " LUFS" + (snap.hasReference ? "   Ref: " + juce::String (snap.reference.lufs, 1) + " LUFS" : juce::String())
                                     : juce::String(),
                      juce::dontSendNotification);
    verdicts.refreshButtons();
    if ((int) proc.getMarkers().size() != markerBox.getNumItems())
        refreshSections();
}

void ReferenceTab::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
    if (dragOver)
    {
        g.setColour (colours::accent.withAlpha (0.15f));
        g.fillRect (getLocalBounds());
        g.setColour (colours::accent);
        g.drawRect (getLocalBounds(), 2);
    }
}

void ReferenceTab::resized()
{
    auto r = getLocalBounds().reduced (10, 4);
    auto row1 = r.removeFromTop (30);
    loadButton.setBounds (row1.removeFromLeft (140).reduced (0, 2));
    row1.removeFromLeft (8);
    auto right = row1.removeFromRight (290);
    liveButton.setBounds (right.removeFromLeft (70).reduced (2));
    songButton.setBounds (right.removeFromLeft (100).reduced (2));
    right.removeFromLeft (10);
    captureButton.setBounds (right.reduced (2));
    for (int i = 0; i < 3; ++i)
        if (refNames[(size_t) i].isVisible())
        {
            refNames[(size_t) i].setBounds (row1.removeFromLeft (130));
            refRemove[(size_t) i].setBounds (row1.removeFromLeft (24).reduced (2, 5));
            row1.removeFromLeft (6);
        }
    if (progressBar.isVisible())
        progressBar.setBounds (row1.removeFromLeft (260).reduced (0, 4));
    refInfo.setBounds (row1);

    r.removeFromTop (4);
    auto row2 = r.removeFromTop (28);
    statusInfo.setBounds (row2.removeFromLeft (330));
    markerName.setBounds (row2.removeFromLeft (170).reduced (0, 2));
    addMarkerButton.setBounds (row2.removeFromLeft (125).reduced (3, 2));
    markerBox.setBounds (row2.removeFromLeft (140).reduced (0, 2));
    removeMarkerButton.setBounds (row2.removeFromLeft (115).reduced (3, 2));
    row2.removeFromLeft (8);
    sectionLabel.setBounds (row2.removeFromLeft (80));
    sectionBox.setBounds (row2.removeFromLeft (150).reduced (0, 2));
    lufsInfo.setBounds (row2);

    r.removeFromTop (6);
    auto left = r.removeFromLeft ((int) (r.getWidth() * 0.58f));
    r.removeFromLeft (8);
    verdicts.setBounds (r);
    bars.setBounds (left.removeFromBottom ((int) (left.getHeight() * 0.36f)));
    left.removeFromBottom (6);
    overlay.setBounds (left);
}
} // namespace mm::ui
