#include "Graphs.h"

namespace maskmap::ui
{
    static juce::String ui_dbText (float db)
    {
        const auto mag = std::round (std::abs (db) * 2.0f) / 2.0f;
        return (db >= 0 ? "+" : juce::String (juce::CharPointer_UTF8 ("\xe2\x88\x92"))) + juce::String (mag, 1) + " dB";
    }

    static juce::String sigOf (const float* v, int n)
    {
        juce::String s;
        for (int i = 0; i < n; ++i) s << juce::String (v[i], 1) << ',';
        return s;
    }

    //==========================================================================
    void OverlayGraph::setData (const MainResults& r)
    {
        hasRef = r.hasReference; hasMix = r.mixValid; hasBefore = r.hasMixBefore && r.match.running;
        ref = r.reference.bandDb; mix = r.mix.bandDb; before = r.mixBefore.bandDb;
        shares.clear();
        for (int i = 0; i < (int) r.tracks.size(); ++i)
            if (r.tracks[(size_t) i].alive)
                shares.push_back ({ r.tracks[(size_t) i].bandShare, { r.tracks[(size_t) i].name, trackColour (r.tracks[(size_t) i], i), 0 } });

        const auto sig = juce::String ((int) hasRef) + juce::String ((int) hasMix) + juce::String ((int) hasBefore) + sigOf (ref.data(), kNumBands) + sigOf (mix.data(), kNumBands) + sigOf (before.data(), kNumBands) + juce::String ((int) shares.size());
        if (sig == signature) return;
        signature = sig;

        float mn = 1e9f, mx = -1e9f;
        for (int b = 1; b < kNumBands - 1; ++b)
        {
            if (hasRef) { mn = std::min (mn, ref[(size_t) b]); mx = std::max (mx, ref[(size_t) b]); }
            if (hasMix) { mn = std::min (mn, mix[(size_t) b]); mx = std::max (mx, mix[(size_t) b]); }
        }
        if (mn > mx) { mn = -40; mx = 0; }
        lo = std::floor ((mn - 4) / 6) * 6; hi = std::ceil ((mx + 4) / 6) * 6;
        if (hi - lo < 24) lo = hi - 24;
        gridCache = {};
        repaint();
    }

    juce::Rectangle<float> OverlayGraph::plotArea() const { return getLocalBounds().toFloat().reduced (8, 6).withTrimmedLeft (28).withTrimmedBottom (32); }
    float OverlayGraph::yFor (float db, juce::Rectangle<float> r) const { return r.getBottom() - (db - lo) / (hi - lo) * r.getHeight(); }

    void OverlayGraph::paint (juce::Graphics& g)
    {
        noteRepaint();
        const auto r = plotArea();
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        if (gridCache.isNull())
        {
            gridCache = juce::Image (juce::Image::ARGB, juce::jmax (1, (int) (getWidth() * scale)), juce::jmax (1, (int) (getHeight() * scale)), true);
            juce::Graphics ig (gridCache);
            ig.addTransform (juce::AffineTransform::scale (scale));
            ig.setColour (colours::panel); ig.fillRect (getLocalBounds());
            ig.setColour (colours::background); ig.fillRect (r);
            ig.setFont (font (10.5f));
            for (float f : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
            {
                const float x = freqToX (f, r.getX(), r.getWidth());
                ig.setColour (colours::border); ig.drawVerticalLine ((int) x, r.getY(), r.getBottom());
                ig.setColour (colours::textFaint);
                ig.drawText (f >= 1000 ? juce::String ((int) (f / 1000)) + "k" : juce::String ((int) f), juce::Rectangle<float> (x - 15, r.getBottom() + 2, 30, 12), juce::Justification::centred);
            }
            for (float db = lo; db <= hi; db += 6)
            {
                const float y = yFor (db, r);
                ig.setColour (colours::border); ig.drawHorizontalLine ((int) y, r.getX(), r.getRight());
                ig.setColour (colours::textFaint);
                ig.drawText (juce::String ((int) db), juce::Rectangle<float> (r.getX() - 28, y - 6, 24, 12), juce::Justification::centredRight);
            }
        }
        g.drawImage (gridCache, getLocalBounds().toFloat());

        if (! hasRef && ! hasMix)
        {
            g.setColour (colours::textDim); g.setFont (font (14.0f));
            g.drawFittedText ("Load a reference and press play to compare.", r.toNearestInt().reduced (10), juce::Justification::centred, 2);
            return;
        }

        auto xOf = [&] (int b) { return freqToX (bandCentres()[(size_t) b], r.getX(), r.getWidth()); };

        if (hasRef && hasMix)
            for (int b = 0; b + 1 < kNumBands; ++b)
            {
                juce::Path p;
                p.startNewSubPath (xOf (b), yFor (mix[(size_t) b], r));
                p.lineTo (xOf (b + 1), yFor (mix[(size_t) b + 1], r));
                p.lineTo (xOf (b + 1), yFor (ref[(size_t) b + 1], r));
                p.lineTo (xOf (b), yFor (ref[(size_t) b], r));
                p.closeSubPath();
                const float d = 0.5f * (mix[(size_t) b] + mix[(size_t) b + 1] - ref[(size_t) b] - ref[(size_t) b + 1]);
                g.setColour ((d > 0 ? colours::over : colours::under).withAlpha (0.35f));
                g.fillPath (p);
            }

        auto line = [&] (const BandArray& v, juce::Colour c, float thick)
        {
            juce::Path p;
            for (int b = 0; b < kNumBands; ++b)
            {
                const float y = yFor (juce::jlimit (lo, hi, v[(size_t) b]), r);
                if (b == 0) p.startNewSubPath (xOf (b), y); else p.lineTo (xOf (b), y);
            }
            g.setColour (c); g.strokePath (p, juce::PathStrokeType (thick));
        };
        if (hasBefore) line (before, colours::textFaint, 1.2f);
        if (hasRef) line (ref, colours::reference, 1.6f);
        if (hasMix) line (mix, colours::accent, 2.0f);

        // legend
        auto lg = juce::Rectangle<float> (r.getRight() - 230, r.getY() + 4, 226, 14);
        g.setFont (font (11.5f));
        auto key = [&] (juce::Colour c, const juce::String& t) { g.setColour (c); g.fillRect (lg.removeFromLeft (10).reduced (0, 5)); lg.removeFromLeft (4); g.setColour (colours::textDim); g.drawText (t, lg.removeFromLeft (64), juce::Justification::centredLeft); };
        if (hasRef) key (colours::reference, "Reference");
        if (hasMix) key (colours::accent, "Your mix");
        if (hasBefore) key (colours::textFaint, "Before");

        // hover: which tracks make up this band
        if (hoverBand >= 0)
        {
            const float x = xOf (hoverBand);
            g.setColour (colours::text.withAlpha (0.3f)); g.drawVerticalLine ((int) x, r.getY(), r.getBottom());
            std::vector<ShareInfo> s;
            for (auto& [arr, info] : shares) if (arr[(size_t) hoverBand] >= 0.05f) s.push_back ({ info.name, info.colour, arr[(size_t) hoverBand] });
            std::sort (s.begin(), s.end(), [] (auto& a, auto& b) { return a.share > b.share; });
            juce::String txt = frequencyText (bandCentres()[(size_t) hoverBand]) + ": ";
            if (hasRef && hasMix) txt << ui_dbText (mix[(size_t) hoverBand] - ref[(size_t) hoverBand]) << " vs reference";
            auto tr = juce::Rectangle<float> (r.getX(), r.getBottom() + 15, r.getWidth(), 15);
            g.setColour (colours::text); g.setFont (font (12.0f));
            g.drawText (txt, tr.removeFromLeft (190), juce::Justification::centredLeft);
            for (size_t i = 0; i < s.size() && i < 4; ++i)
            {
                g.setColour (s[i].colour); g.fillRect (tr.removeFromLeft (8).reduced (0, 4));
                tr.removeFromLeft (4);
                g.setColour (colours::textDim);
                const auto t = s[i].name + " " + juce::String ((int) std::round (s[i].share * 100)) + "%";
                g.drawText (t, tr.removeFromLeft ((float) juce::GlyphArrangement::getStringWidthInt (font (12.0f), t) + 12), juce::Justification::centredLeft);
            }
        }
    }

    void OverlayGraph::mouseMove (const juce::MouseEvent& e)
    {
        const auto r = plotArea();
        int best = -1; float bd = 1e9f;
        if (r.contains (e.position))
            for (int b = 0; b < kNumBands; ++b)
            {
                const float d = std::abs (freqToX (bandCentres()[(size_t) b], r.getX(), r.getWidth()) - e.position.x);
                if (d < bd) { bd = d; best = b; }
            }
        if (best != hoverBand) { hoverBand = best; repaint(); }
    }

    //==========================================================================
    void BandBars::setData (const MainResults& r)
    {
        valid = r.hasReference && r.mixValid;
        diff = r.diff;
        shares.clear();
        for (int i = 0; i < (int) r.tracks.size(); ++i)
            if (r.tracks[(size_t) i].alive)
                shares.push_back ({ r.tracks[(size_t) i].share, { r.tracks[(size_t) i].name, trackColour (r.tracks[(size_t) i], i), 0 } });
        const auto sig = juce::String ((int) valid) + sigOf (diff.data(), kNumSummary) + juce::String ((int) shares.size());
        if (sig != signature) { signature = sig; repaint(); }
    }

    void BandBars::paint (juce::Graphics& g)
    {
        noteRepaint();
        g.fillAll (colours::panel);
        auto area = getLocalBounds().toFloat().reduced (8, 6);
        auto bottom = area.removeFromBottom (hover >= 0 ? 52.0f : 34.0f);
        const float range = 9.0f;
        const float mid = area.getCentreY();
        auto yOf = [&] (float db) { return mid - juce::jlimit (-range, range, db) / range * area.getHeight() * 0.5f; };

        g.setColour (colours::good.withAlpha (0.12f));
        g.fillRect (juce::Rectangle<float>::leftTopRightBottom (area.getX(), yOf (1.5f), area.getRight(), yOf (-1.5f)));
        g.setColour (colours::border); g.drawHorizontalLine ((int) mid, area.getX(), area.getRight());

        const float w = area.getWidth() / kNumSummary;
        g.setFont (font (11.0f));
        for (int s = 0; s < kNumSummary; ++s)
        {
            const float x = area.getX() + s * w;
            if (valid)
            {
                const float d = diff[(size_t) s];
                const float y = yOf (d);
                g.setColour (severityColour (d));
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (x + w * 0.2f, std::min (y, mid), x + w * 0.8f, std::max (y, mid) + (std::abs (d) < 0.2f ? 2.0f : 0.0f)));
                // value sits on the other side of the zero line, so it never hits the labels
                g.setColour (colours::text);
                g.drawText (ui_dbText (d), juce::Rectangle<float> (x, d >= 0 ? mid + 3 : mid - 16, w, 13), juce::Justification::centred);
            }
            g.setColour (s == hover ? colours::text : colours::textDim);
            g.drawText (summaryName (s), juce::Rectangle<float> (x, bottom.getY() + 2, w, 13), juce::Justification::centred);
            if (valid)
            {
                g.setColour (severityColour (diff[(size_t) s]).brighter (0.3f));
                g.drawText (severityWord (diff[(size_t) s]), juce::Rectangle<float> (x, bottom.getY() + 16, w, 13), juce::Justification::centred);
            }
        }
        if (! valid)
        {
            g.setColour (colours::textFaint); g.setFont (font (13.0f));
            g.drawFittedText ("Band balance appears once a reference is loaded and the song is playing.", area.toNearestInt().reduced (10), juce::Justification::centred, 3);
        }
        if (hover >= 0)
        {
            std::vector<ShareInfo> s;
            for (auto& [arr, info] : shares) if (arr[(size_t) hover] >= 0.05f) s.push_back ({ info.name, info.colour, arr[(size_t) hover] });
            std::sort (s.begin(), s.end(), [] (auto& a, auto& b) { return a.share > b.share; });
            auto tr = juce::Rectangle<float> (area.getX(), bottom.getBottom() - 16, area.getWidth(), 15);
            g.setFont (font (12.0f));
            if (s.empty()) { g.setColour (colours::textFaint); g.drawText ("No track data for this band yet.", tr, juce::Justification::centredLeft); }
            for (size_t i = 0; i < s.size() && i < 4; ++i)
            {
                g.setColour (s[i].colour); g.fillRect (tr.removeFromLeft (8).reduced (0, 4)); tr.removeFromLeft (4);
                g.setColour (colours::textDim);
                const auto t = s[i].name + " " + juce::String ((int) std::round (s[i].share * 100)) + "%";
                g.drawText (t, tr.removeFromLeft ((float) juce::GlyphArrangement::getStringWidthInt (font (12.0f), t) + 12), juce::Justification::centredLeft);
            }
        }
    }

    void BandBars::mouseMove (const juce::MouseEvent& e)
    {
        const auto area = getLocalBounds().toFloat().reduced (8, 6);
        const int s = juce::jlimit (0, kNumSummary - 1, (int) ((e.position.x - area.getX()) / (area.getWidth() / kNumSummary)));
        if (s != hover) { hover = s; repaint(); }
    }

    //==========================================================================
    void MatchBars::setData (const MatchStatus& m, bool hasRef, const SummaryArray& liveDiff)
    {
        valid = hasRef;
        hasStart = m.hasStartDiff && (m.running || m.finished);
        start = m.startDiff;
        now = (m.running || m.finished) && m.round > 0 ? m.nowDiff : liveDiff;
        const auto sig = juce::String ((int) valid) + juce::String ((int) hasStart) + sigOf (start.data(), kNumSummary) + sigOf (now.data(), kNumSummary);
        if (sig != signature) { signature = sig; repaint(); }
    }

    void MatchBars::paint (juce::Graphics& g)
    {
        noteRepaint();
        g.fillAll (colours::panel);
        auto area = getLocalBounds().toFloat().reduced (6, 4);
        auto labels = area.removeFromBottom (14);
        if (! valid)
        {
            g.setColour (colours::textFaint); g.setFont (font (12.0f));
            g.drawFittedText ("Load a reference to see each band move into the balanced zone.", area.toNearestInt(), juce::Justification::centred, 3);
            return;
        }
        const float range = 9.0f, mid = area.getCentreY();
        auto yOf = [&] (float db) { return mid - juce::jlimit (-range, range, db) / range * area.getHeight() * 0.5f; };
        g.setColour (colours::good.withAlpha (0.15f));
        g.fillRect (juce::Rectangle<float>::leftTopRightBottom (area.getX(), yOf (1.5f), area.getRight(), yOf (-1.5f)));
        g.setColour (colours::border); g.drawHorizontalLine ((int) mid, area.getX(), area.getRight());

        const float w = area.getWidth() / kNumSummary;
        g.setFont (font (10.5f));
        for (int s = 0; s < kNumSummary; ++s)
        {
            const float x = area.getX() + s * w;
            const float d = now[(size_t) s];
            const float y = yOf (d);
            const bool ok = std::abs (d) <= kBalancedDb;
            g.setColour (severityColour (d));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (x + w * 0.3f, std::min (y, mid), x + w * 0.7f, std::max (y, mid) + 1.0f));
            if (hasStart)
            {
                const float ys = yOf (start[(size_t) s]);
                g.setColour (colours::text.withAlpha (0.8f));
                g.drawRect (juce::Rectangle<float> (x + w * 0.18f, ys - 2, w * 0.64f, 4), 1.2f);
            }
            if (ok)
            {
                g.setColour (colours::good);
                g.drawText (juce::String (juce::CharPointer_UTF8 ("\xe2\x9c\x93")), juce::Rectangle<float> (x, area.getY(), w, 12), juce::Justification::centred);
            }
            g.setColour (colours::textDim);
            g.drawText (summaryName (s), juce::Rectangle<float> (x - 4, labels.getY(), w + 8, 14), juce::Justification::centred);
        }
    }

    //==========================================================================
    void ScoreChart::setData (const std::vector<float>& s)
    {
        if (s != scores) { scores = s; repaint(); }
    }

    void ScoreChart::paint (juce::Graphics& g)
    {
        noteRepaint();
        g.fillAll (colours::panel);
        auto r = getLocalBounds().toFloat().reduced (6, 6).withTrimmedLeft (26);
        g.setFont (font (10.0f));
        for (int v : { 0, 50, 100 })
        {
            const float y = r.getBottom() - v / 100.0f * r.getHeight();
            g.setColour (colours::border); g.drawHorizontalLine ((int) y, r.getX(), r.getRight());
            g.setColour (colours::textFaint); g.drawText (juce::String (v) + "%", juce::Rectangle<float> (r.getX() - 28, y - 6, 26, 12), juce::Justification::centredRight);
        }
        if (scores.size() < 1)
        {
            g.setColour (colours::textFaint); g.setFont (font (12.0f));
            g.drawText ("Match score per round appears here.", r, juce::Justification::centred);
            return;
        }
        juce::Path p;
        const int n = (int) scores.size();
        for (int i = 0; i < n; ++i)
        {
            const float x = n == 1 ? r.getCentreX() : r.getX() + r.getWidth() * i / (float) (std::max (n - 1, 1));
            const float y = r.getBottom() - juce::jlimit (0.0f, 100.0f, scores[(size_t) i]) / 100.0f * r.getHeight();
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
            g.setColour (colours::accent); g.fillEllipse (x - 2.5f, y - 2.5f, 5, 5);
        }
        g.setColour (colours::accent); g.strokePath (p, juce::PathStrokeType (1.6f));
    }
}
