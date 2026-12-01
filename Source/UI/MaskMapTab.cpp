#include "MaskMapTab.h"
#include "../Engine/MainEngine.h"
#include "../Engine/Analysis.h"
#include "../Core/Phrases.h"

namespace maskmap::ui
{
    static juce::String timeText (double s)
    {
        const int t = (int) std::max (0.0, s);
        return juce::String (t / 60) + ":" + juce::String (t % 60).paddedLeft ('0', 2);
    }

    //==========================================================================
    Heatmap::Heatmap()
    {
        hbar.addListener (this); vbar.addListener (this);
        hbar.setAutoHide (false);
        addAndMakeVisible (hbar); addAndMakeVisible (vbar);
        setOpaque (true);
    }

    juce::Rectangle<int> Heatmap::plotArea() const { return getLocalBounds().withTrimmedTop (22).withTrimmedBottom (10).withTrimmedRight (10); }

    void Heatmap::resized()
    {
        hbar.setBounds (getLocalBounds().removeFromBottom (10).withTrimmedRight (10));
        vbar.setBounds (getLocalBounds().removeFromRight (10).withTrimmedTop (22).withTrimmedBottom (10));
        fullRedraw();
    }

    void Heatmap::update (const MainResults& r, uint32_t counter)
    {
        // which lanes to show: tracks that are alive or have history
        std::vector<LaneView> lanes;
        juce::String sig;
        for (int i = 0; i < (int) r.tracks.size(); ++i)
        {
            const auto& t = r.tracks[(size_t) i];
            LaneView v; v.lane = i; v.name = t.name.isNotEmpty() ? t.name : juce::String ("Track ") + juce::String (i + 1); v.colour = trackColour (t, i);
            v.regionScore.fill (0.0f);
            lanes.push_back (v);
            sig << v.name << (int) v.colour.getARGB() << ';';
        }
        for (const auto& c : r.clashes)
            for (auto& v : lanes)
                if (v.lane == c.laneA || v.lane == c.laneB)
                    for (int b = c.firstBand; b <= c.lastBand; ++b)
                        v.regionScore[(size_t) b] = std::max (v.regionScore[(size_t) b], c.score);
        for (auto& v : lanes) for (auto s : v.regionScore) sig << juce::String (s, 1);
        clashes = r.clashes;
        juce::String msig, oldSig;
        for (auto& m : r.markers) msig << m.name << m.timeSec << ';';
        for (auto& m : markers) oldSig << m.name << m.timeSec << ';';
        const bool markersChanged = msig != oldSig;
        markers = r.markers;
        if (selected >= (int) clashes.size()) selected = -1;

        bool full = false;
        if (sig != laneSig) { laneSig = sig; shown = std::move (lanes); full = true; }
        if (markersChanged) repaint();

        if (counter != lastCounter && getEngine)
        {
            lastCounter = counter;
            if (auto* e = getEngine())
            {
                MainEngine::HistoryAccess h (*e);
                newest = h.newestSlot();
            }
            const double visible = plotArea().getWidth() / pxPerSlot();
            if (follow && newest >= 0 && (newest > viewStart + visible * 0.95 || newest < viewStart))
            {
                viewStart = std::max (0.0, (double) newest - visible * 0.75);
                full = true;
            }
            if (! full)
            {
                if (newest < drawnNewest) full = true;
                else if (newest > drawnNewest) { renderColumns (drawnNewest + 1, newest); drawnNewest = newest; }
            }
            updateScrollbars();
        }
        if (full) fullRedraw();
    }

    void Heatmap::updateScrollbars()
    {
        const juce::ScopedValueSetter<bool> s (updatingBars, true);
        const double visible = plotArea().getWidth() / pxPerSlot();
        hbar.setRangeLimits (0.0, std::max ((double) newest + 20.0, viewStart + visible));
        hbar.setCurrentRange (viewStart, visible, juce::dontSendNotification);
        const int total = (int) shown.size() * laneHeight();
        vbar.setRangeLimits (0.0, std::max (total, plotArea().getHeight()));
        vbar.setCurrentRange (laneScroll, plotArea().getHeight(), juce::dontSendNotification);
    }

    void Heatmap::scrollBarMoved (juce::ScrollBar* bar, double start)
    {
        if (updatingBars) return;
        if (bar == &hbar) { viewStart = start; follow = false; }
        else laneScroll = (int) start;
        fullRedraw();
    }

    void Heatmap::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
    {
        if (e.mods.isShiftDown() || std::abs (w.deltaX) > std::abs (w.deltaY))
        {
            viewStart = std::max (0.0, viewStart - (w.deltaX != 0 ? w.deltaX : w.deltaY) * 200.0 / pxPerSlot());
            follow = false;
        }
        else
        {
            const int total = (int) shown.size() * laneHeight();
            laneScroll = juce::jlimit (0, std::max (0, total - plotArea().getHeight()), laneScroll - (int) (w.deltaY * 200));
        }
        updateScrollbars();
        fullRedraw();
    }

    void Heatmap::zoom (int delta)
    {
        const auto r = plotArea();
        const double centre = viewStart + r.getWidth() / pxPerSlot() * 0.5;
        zoomIndex = juce::jlimit (0, (int) zoomLevels.size() - 1, zoomIndex + delta);
        viewStart = std::max (0.0, centre - r.getWidth() / pxPerSlot() * 0.5);
        updateScrollbars();
        fullRedraw();
    }

    void Heatmap::fullRedraw()
    {
        const auto r = plotArea();
        if (r.isEmpty()) return;
        image = juce::Image (juce::Image::RGB, r.getWidth(), r.getHeight(), true);
        juce::Graphics ig (image);
        ig.fillAll (colours::background);
        const double visible = r.getWidth() / pxPerSlot();
        drawnNewest = newest;
        renderColumns ((int64_t) std::floor (viewStart), (int64_t) std::ceil (viewStart + visible));
        repaint();
    }

    void Heatmap::renderColumns (int64_t from, int64_t to)
    {
        if (image.isNull() || ! getEngine) return;
        auto* engine = getEngine();
        if (engine == nullptr) return;
        const auto r = plotArea();
        from = std::max (from, (int64_t) std::floor (viewStart));
        to = std::min (to, (int64_t) std::ceil (viewStart + r.getWidth() / pxPerSlot()));
        if (to < from) return;

        juce::Image::BitmapData bd (image, juce::Image::BitmapData::writeOnly);
        const int lh = laneHeight();
        MainEngine::HistoryAccess h (*engine);

        for (int64_t s = from; s <= to; ++s)
        {
            const int x0 = (int) std::floor ((s - viewStart) * pxPerSlot());
            const int x1 = std::max (x0 + 1, (int) std::floor ((s + 1 - viewStart) * pxPerSlot()));
            if (x1 <= 0 || x0 >= image.getWidth()) continue;

            for (size_t li = 0; li < shown.size(); ++li)
            {
                const auto& lv = shown[li];
                const int top = (int) li * lh - laneScroll + 16;
                if (top + kNumBands * 2 < 0 || top >= image.getHeight()) continue;
                const uint8_t* lvls = h.level (lv.lane, s);
                const uint8_t* cl = h.clash (lv.lane, s);

                for (int b = 0; b < kNumBands; ++b)
                {
                    juce::Colour c = colours::background;
                    if (lvls != nullptr && lvls[b] > 2)
                    {
                        const float db = MainEngine::unquant (lvls[b]);
                        const float v = juce::jlimit (0.0f, 1.0f, (db + 70.0f) / 60.0f);
                        c = colours::background.interpolatedWith (lv.colour, 0.1f + 0.45f * v);
                        if (cl != nullptr && cl[b] > 40 && lv.regionScore[(size_t) b] >= kMinClash)
                        {
                            const float heat = (cl[b] / 255.0f) * juce::jlimit (0.3f, 1.0f, lv.regionScore[(size_t) b] / 0.8f);
                            c = c.interpolatedWith (colours::hot, 0.25f + 0.75f * heat);
                        }
                    }
                    const int y0 = top + (kNumBands - 1 - b) * 2;
                    for (int y = y0; y < y0 + 2; ++y)
                    {
                        if (y < 0 || y >= image.getHeight()) continue;
                        for (int x = std::max (0, x0); x < std::min (x1, image.getWidth()); ++x)
                            bd.setPixelColour (x, y, c);
                    }
                }
            }
        }
        repaint (r);
    }

    void Heatmap::paint (juce::Graphics& g)
    {
        noteRepaint();
        g.fillAll (colours::background);
        const auto r = plotArea();
        if (! image.isNull())
        {
            g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
            g.drawImageAt (image, r.getX(), r.getY());
        }

        if (shown.empty())
        {
            g.setColour (colours::textDim); g.setFont (font (14.0f));
            g.drawFittedText ("Put MaskMap in Send mode on your tracks and press play. Each track gets a lane here; hot colours show where tracks cover each other up.",
                              r.reduced (30), juce::Justification::centred, 4);
        }

        // lane names
        const int lh = laneHeight();
        g.setFont (font (11.5f));
        for (size_t li = 0; li < shown.size(); ++li)
        {
            const int top = r.getY() + (int) li * lh - laneScroll;
            if (top + lh < r.getY() || top > r.getBottom()) continue;
            g.setColour (colours::panel);
            g.fillRect (r.getX(), top, r.getWidth(), 15);
            g.setColour (shown[li].colour);
            g.fillRect (r.getX() + 4, top + 3, 8, 9);
            g.setColour (colours::text);
            g.drawText (shown[li].name, r.getX() + 16, top, 200, 15, juce::Justification::centredLeft);
        }

        // time ruler + section markers
        g.setColour (colours::panel); g.fillRect (0, 0, getWidth(), 22);
        g.setColour (colours::textFaint); g.setFont (font (10.5f));
        const double secPx = pxPerSlot() * 10.0;
        const int step = secPx >= 20 ? 5 : (secPx >= 5 ? 15 : 30);
        for (int t = ((int) (viewStart / 10.0) / step) * step; t * 10.0 < viewStart + r.getWidth() / pxPerSlot(); t += step)
        {
            const float x = r.getX() + (float) ((t * 10.0 - viewStart) * pxPerSlot());
            if (x < r.getX()) continue;
            g.drawVerticalLine ((int) x, 14.0f, 22.0f);
            g.drawText (timeText (t), (int) x + 2, 2, 50, 12, juce::Justification::centredLeft);
        }
        for (const auto& m : markers)
        {
            const float x = r.getX() + (float) ((m.timeSec * 10.0 - viewStart) * pxPerSlot());
            if (x < r.getX() || x > r.getRight()) continue;
            g.setColour (colours::warn.withAlpha (0.8f));
            g.drawVerticalLine ((int) x, 0.0f, (float) r.getBottom());
            g.drawText (m.name, (int) x + 3, 0, 120, 12, juce::Justification::centredLeft);
        }

        // selected clash outline
        if (selected >= 0 && selected < (int) clashes.size())
        {
            const auto& c = clashes[(size_t) selected];
            g.setColour (juce::Colours::white);
            for (size_t li = 0; li < shown.size(); ++li)
            {
                if (shown[li].lane != c.laneA && shown[li].lane != c.laneB) continue;
                const int top = r.getY() + (int) li * lh - laneScroll + 16;
                const int y0 = top + (kNumBands - 1 - c.lastBand) * 2, y1 = top + (kNumBands - c.firstBand) * 2;
                if (c.segments.empty())
                    g.drawRect (r.getX(), y0, r.getWidth(), y1 - y0, 1);
                for (const auto& [a, b] : c.segments)
                {
                    const float x0 = r.getX() + (float) ((a * 10.0 - viewStart) * pxPerSlot());
                    const float x1 = r.getX() + (float) ((b * 10.0 - viewStart) * pxPerSlot());
                    if (x1 < r.getX() || x0 > r.getRight()) continue;
                    g.drawRect (juce::Rectangle<float>::leftTopRightBottom (std::max (x0, (float) r.getX()), (float) y0, std::min (x1, (float) r.getRight()), (float) y1), 1.5f);
                }
            }
        }
    }

    void Heatmap::mouseDown (const juce::MouseEvent& e)
    {
        const auto r = plotArea();
        if (! r.contains (e.getPosition())) return;
        const int lh = laneHeight();
        const int li = (e.y - r.getY() + laneScroll) / lh;
        if (li < 0 || li >= (int) shown.size()) return;
        const int within = (e.y - r.getY() + laneScroll) % lh - 16;
        const int band = juce::jlimit (0, kNumBands - 1, kNumBands - 1 - within / 2);
        const double t = (viewStart + (e.x - r.getX()) / pxPerSlot()) / 10.0;
        const int lane = shown[(size_t) li].lane;

        int best = -1; float bestScore = 0;
        for (int i = 0; i < (int) clashes.size(); ++i)
        {
            const auto& c = clashes[(size_t) i];
            if (c.laneA != lane && c.laneB != lane) continue;
            if (band < c.firstBand - 1 || band > c.lastBand + 1) continue;
            bool inTime = c.segments.empty();
            for (const auto& [a, b] : c.segments) inTime = inTime || (t >= a - 0.5 && t <= b + 0.5);
            if (inTime && c.score > bestScore) { bestScore = c.score; best = i; }
        }
        selected = best;
        repaint();
        if (onSelect) onSelect (best);
    }

    void Heatmap::selectClash (int index)
    {
        selected = index;
        if (index >= 0 && index < (int) clashes.size())
        {
            const auto& c = clashes[(size_t) index];
            if (! c.segments.empty())
            {
                follow = false;
                viewStart = std::max (0.0, c.segments.front().first * 10.0 - 20.0);
            }
            for (size_t li = 0; li < shown.size(); ++li)
                if (shown[li].lane == c.laneA)
                    laneScroll = juce::jlimit (0, std::max (0, (int) shown.size() * laneHeight() - plotArea().getHeight()), (int) li * laneHeight() - 10);
            updateScrollbars();
            fullRedraw();
        }
        repaint();
    }

    //==========================================================================
    MaskMapTab::MaskMapTab()
    {
        heatmap.onSelect = [this] (int i) { selectedClash = i; describeSelection(); };
        addAndMakeVisible (heatmap);
        zoomIn.onClick = [this] { heatmap.zoom (1); };
        zoomOut.onClick = [this] { heatmap.zoom (-1); };
        zoomIn.setTooltip ("Zoom in on time.");
        zoomOut.setTooltip ("Zoom out on time.");
        followBtn.setClickingTogglesState (true);
        followBtn.setToggleState (true, juce::dontSendNotification);
        followBtn.setTooltip ("Keep the newest part of the song in view.");
        followBtn.onClick = [this] { heatmap.setFollow (followBtn.getToggleState()); };
        for (auto* b : { &zoomIn, &zoomOut, &followBtn }) addAndMakeVisible (*b);

        styleLabel (caption, 13.0f, colours::textDim, true);
        caption.setText ("Who's covering whom, and when (click a hot area for details)", juce::dontSendNotification);
        styleLabel (info, 13.0f, colours::text);
        info.setJustificationType (juce::Justification::topLeft);
        info.setText ("Hot colours = tracks covering each other up. Brighter = worse.", juce::dontSendNotification);
        styleLabel (balanceCaption, 13.0f, colours::textDim, true);
        balanceCaption.setText ("Balance vs reference", juce::dontSendNotification);
        styleLabel (planCaption, 13.0f, colours::textDim, true);
        planCaption.setText ("Fix plan: what 'Apply recommended fixes' will work on", juce::dontSendNotification);
        styleLabel (optionalNote, 11.5f, colours::textFaint);
        optionalNote.setText ("Items marked optional are left alone unless 'Include optional fixes' is ticked in Settings.", juce::dontSendNotification);
        for (auto* l : { &caption, &info, &balanceCaption, &planCaption, &optionalNote }) addAndMakeVisible (*l);
        balance.setEmptyText ("Load a reference in the Reference Check tab to see which bands are lacking or excessive, and which tracks are responsible.");
        plan.setEmptyText ("No fixes needed right now. Press play so MaskMap can listen.");
        addAndMakeVisible (balance);
        addAndMakeVisible (plan);
    }

    void MaskMapTab::showClash (int index)
    {
        selectedClash = index;
        heatmap.selectClash (index);
        followBtn.setToggleState (heatmap.isFollowing(), juce::dontSendNotification);
        describeSelection();
    }

    void MaskMapTab::describeSelection()
    {
        if (last == nullptr || selectedClash < 0 || selectedClash >= (int) last->clashes.size())
        {
            info.setText ("Hot colours = tracks covering each other up. Brighter = worse. Click one for details.", juce::dontSendNotification);
            return;
        }
        const auto& c = last->clashes[(size_t) selectedClash];
        const auto& A = last->tracks[(size_t) c.laneA]; const auto& B = last->tracks[(size_t) c.laneB];
        juce::String t;
        t << A.name << " vs " << B.name << "  |  " << bandRangeText (c.firstBand, c.lastBand)
          << "  |  severity " << juce::String (c.score, 2) << (c.significant() ? " (significant)" : " (minor)")
          << "  |  " << (c.intermittent ? "only some of the time" : "most of the time") << "\n";
        juce::StringArray when;
        for (size_t i = 0; i < c.segments.size() && i < 6; ++i)
            when.add (timeText (c.segments[i].first) + "-" + timeText (c.segments[i].second));
        if (when.size() > 0) t << "When: " << when.joinIntoString (", ") << (c.segments.size() > 6 ? "..." : "");
        if (c.sections.size() > 0) t << "   In: " << c.sections.joinIntoString (", ");
        t << "\nThe " << B.name << " is the one MaskMap will trim (the " << A.name << " is " << (importance (A.kind) > importance (B.kind) ? "more important here" : "the quieter one") << ").";
        info.setText (t, juce::dontSendNotification);
    }

    void MaskMapTab::update (const MainResults& r, uint32_t counter)
    {
        last = std::make_shared<MainResults> (r);
        heatmap.update (r, counter);
        followBtn.setToggleState (heatmap.isFollowing(), juce::dontSendNotification);
        if (selectedClash >= (int) r.clashes.size()) selectedClash = -1;
        describeSelection();

        std::vector<RowList::Row> b;
        if (r.hasReference && r.mixValid)
            for (int s = 0; s < kNumSummary; ++s)
            {
                const float d = r.diff[(size_t) s];
                RowList::Row row;
                const auto state = std::abs (d) <= kBalancedDb ? juce::String ("balanced") : (d > 0 ? juce::String ("excessive") : juce::String ("lacking"));
                row.text = juce::String (summaryName (s)) + " (" + summaryRangeText (s) + "): " + state + " (" + (d >= 0 ? "+" : "") + juce::String (d, 1) + " dB)";
                row.dotColour = severityColour (d);
                row.dim = std::abs (d) <= kBalancedDb;
                if (! row.dim)
                {
                    std::vector<std::pair<float, juce::String>> sh;
                    for (const auto& t : r.tracks) if (t.alive && t.share[(size_t) s] >= 0.05f) sh.push_back ({ t.share[(size_t) s], t.name });
                    std::sort (sh.begin(), sh.end(), [] (auto& x, auto& y) { return x.first > y.first; });
                    juce::StringArray parts;
                    for (size_t i = 0; i < sh.size() && i < 4; ++i) parts.add (sh[i].second + " " + juce::String ((int) std::round (sh[i].first * 100)) + "%");
                    row.subline = parts.isEmpty() ? juce::String ("No track data for this band yet.") : "Energy here: " + parts.joinIntoString (", ");
                }
                b.push_back (row);
            }
        balance.setRows (std::move (b));

        std::vector<RowList::Row> p;
        const bool showProgress = r.match.running || r.match.finished;
        for (const auto& item : r.plan)
        {
            RowList::Row row;
            row.text = item.text;
            if (item.optional) { row.tag = "optional"; row.dim = ! r.includeOptional; }
            if (showProgress && ! item.moves.empty() && (! item.optional || r.includeOptional)) { row.progress = item.progress; row.tick = item.done; }
            row.dotColour = item.isClash ? colours::hot : colours::accent;
            p.push_back (row);
        }
        plan.setRows (std::move (p));
    }

    void MaskMapTab::paint (juce::Graphics& g) { noteRepaint(); g.fillAll (colours::background); }

    void MaskMapTab::resized()
    {
        auto a = getLocalBounds().reduced (12, 10);
        auto right = a.removeFromRight (juce::jmax (280, a.getWidth() * 34 / 100));
        a.removeFromRight (10);

        auto bar = a.removeFromTop (26);
        followBtn.setBounds (bar.removeFromRight (130));
        bar.removeFromRight (6);
        zoomIn.setBounds (bar.removeFromRight (28));
        zoomOut.setBounds (bar.removeFromRight (28));
        caption.setBounds (bar);
        a.removeFromTop (4);
        info.setBounds (a.removeFromBottom (58));
        a.removeFromBottom (4);
        heatmap.setBounds (a);

        balanceCaption.setBounds (right.removeFromTop (20));
        balance.setBounds (right.removeFromTop (juce::jmax (120, right.getHeight() * 40 / 100)));
        right.removeFromTop (8);
        planCaption.setBounds (right.removeFromTop (20));
        optionalNote.setBounds (right.removeFromBottom (30));
        plan.setBounds (right);
        optionalNote.setJustificationType (juce::Justification::topLeft);
    }
}
