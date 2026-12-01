#include "Widgets.h"
#include "../PluginProcessor.h"

namespace maskmap::ui
{
    void noteRepaint() { MaskMapProcessor::repaintCount.fetch_add (1, std::memory_order_relaxed); }

    float freqToX (float f, float x0, float w)
    {
        return x0 + w * (std::log10 (juce::jlimit (20.0f, 20000.0f, f)) - std::log10 (20.0f)) / 3.0f;
    }

    //==========================================================================
    RowList::RowList()
    {
        viewport.setViewedComponent (&content, false);
        viewport.setScrollBarsShown (true, false);
        viewport.setScrollBarThickness (8);
        addAndMakeVisible (viewport);
    }

    juce::String RowList::signature() const
    {
        juce::String s;
        for (const auto& r : rows)
            s << r.text << '|' << r.subline << '|' << r.tag << '|' << (int) (r.progress * 100) << (r.tick ? "t" : "") << (r.highlight ? "h" : "")
              << (r.dim ? "d" : "") << (int) r.colour.getARGB() << (r.curve.has_value() ? juce::String (r.curve->responseDb (300.0f, 1.0f) + r.curve->responseDb (3000.0f, 1.0f), 2) : juce::String()) << '\n';
        return s;
    }

    void RowList::setRows (std::vector<Row> r)
    {
        rows = std::move (r);
        const auto sig = signature();
        if (sig == lastSignature) return;   // nothing changed: no relayout, no repaint
        lastSignature = sig;
        layoutRows();
        content.repaint();
    }

    void RowList::resized()
    {
        viewport.setBounds (getLocalBounds());
        if (getWidth() != lastWidth) layoutRows();
    }

    void RowList::layoutRows()
    {
        lastWidth = getWidth();
        const int w = juce::jmax (50, getWidth() - 10);
        rowRects.clear(); linkRects.clear(); mainLayouts.clear(); subLayouts.clear();
        int y = 4;
        for (const auto& r : rows)
        {
            const int curveW = r.curve.has_value() ? 70 : 0;
            const int textX = 14 + (r.tick || r.progress >= 0 ? 18 : 0);
            const int textW = juce::jmax (40, w - textX - curveW - 8);

            juce::AttributedString main;
            if (r.tag.isNotEmpty()) main.append ("[" + r.tag + "] ", font (12.5f), colours::textFaint);
            main.append (r.text, font (14.5f), r.dim ? colours::textDim : r.colour);
            main.setWordWrap (juce::AttributedString::byWord);
            juce::TextLayout ml; ml.createLayout (main, (float) textW);

            juce::TextLayout sl;
            if (r.subline.isNotEmpty())
            {
                juce::AttributedString sub;
                sub.append (r.subline, font (12.5f), colours::textDim);
                sub.setWordWrap (juce::AttributedString::byWord);
                sl.createLayout (sub, (float) textW);
            }
            const int h = (int) std::ceil (ml.getHeight() + (r.subline.isNotEmpty() ? sl.getHeight() + 3 : 0))
                        + (r.link.isNotEmpty() ? 18 : 0) + (r.progress >= 0 ? 6 : 0) + 12;
            rowRects.push_back ({ 0, y, w, juce::jmax (h, r.curve.has_value() ? 36 : 0) });
            mainLayouts.push_back (std::move (ml));
            subLayouts.push_back (std::move (sl));
            y += rowRects.back().getHeight() + 2;
        }
        content.setSize (w, juce::jmax (y + 4, viewport.getHeight()));
    }

    void RowList::Content::paint (juce::Graphics& g)
    {
        noteRepaint();
        auto& o = owner;
        o.linkRects.assign (o.rows.size(), {});
        if (o.rows.empty())
        {
            g.setColour (colours::textFaint);
            g.setFont (font (14.0f));
            g.drawFittedText (o.emptyText, getLocalBounds().reduced (12), juce::Justification::topLeft, 4);
            return;
        }
        for (size_t i = 0; i < o.rows.size() && i < o.rowRects.size(); ++i)
        {
            const auto& r = o.rows[i];
            auto rect = o.rowRects[i];
            g.setColour (r.highlight ? colours::panelLight.brighter (0.05f) : colours::panel);
            g.fillRect (rect);
            if (r.dotColour.getAlpha() > 0) { g.setColour (r.dotColour); g.fillRect (rect.getX(), rect.getY(), 4, rect.getHeight()); }

            const int curveW = r.curve.has_value() ? 70 : 0;
            int x = rect.getX() + 14;
            if (r.tick || r.progress >= 0)
            {
                auto box = juce::Rectangle<float> ((float) x, (float) rect.getY() + 8, 12, 12);
                g.setColour (r.tick ? colours::good : colours::border);
                if (r.tick) g.fillRect (box); else g.drawRect (box, 1.5f);
                if (r.tick)
                {
                    juce::Path p; p.startNewSubPath (box.getX() + 2.5f, box.getCentreY()); p.lineTo (box.getX() + 5, box.getBottom() - 3); p.lineTo (box.getRight() - 2, box.getY() + 3);
                    g.setColour (juce::Colours::white); g.strokePath (p, juce::PathStrokeType (1.8f));
                }
                x += 18;
            }
            const float textW = (float) (rect.getRight() - x - curveW - 8);
            float y = (float) rect.getY() + 6;
            o.mainLayouts[i].draw (g, { (float) x, y, textW, o.mainLayouts[i].getHeight() });
            y += o.mainLayouts[i].getHeight();
            if (r.subline.isNotEmpty())
            {
                y += 3;
                o.subLayouts[i].draw (g, { (float) x, y, textW, o.subLayouts[i].getHeight() });
                y += o.subLayouts[i].getHeight();
            }
            if (r.link.isNotEmpty())
            {
                auto lr = juce::Rectangle<int> (x, (int) y + 2, 160, 16);
                g.setColour (colours::accent);
                g.setFont (font (12.5f));
                g.drawText (r.link + "  >", lr, juce::Justification::centredLeft);
                o.linkRects[i] = lr;
                y += 18;
            }
            if (r.progress >= 0)
            {
                auto pr = juce::Rectangle<float> ((float) x, y + 3, juce::jmin (textW, 220.0f), 3);
                g.setColour (colours::panelLight); g.fillRect (pr);
                g.setColour (r.tick ? colours::good : colours::accent); g.fillRect (pr.withWidth (pr.getWidth() * r.progress));
            }
            if (r.curve.has_value())
                drawMiniCurve (g, juce::Rectangle<float> ((float) rect.getRight() - 72, (float) rect.getY() + 5, 66, (float) rect.getHeight() - 10), *r.curve,
                               r.dotColour.getAlpha() > 0 ? r.dotColour : colours::accent);
        }
    }

    void RowList::Content::mouseMove (const juce::MouseEvent& e)
    {
        bool overLink = false;
        for (auto& r : owner.linkRects) overLink = overLink || r.contains (e.getPosition());
        setMouseCursor (overLink ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }

    void RowList::Content::mouseUp (const juce::MouseEvent& e)
    {
        for (size_t i = 0; i < owner.linkRects.size(); ++i)
            if (owner.linkRects[i].contains (e.getPosition()) && owner.onLinkClicked)
                owner.onLinkClicked (owner.rows[i].id);
    }

    //==========================================================================
    void drawMiniCurve (juce::Graphics& g, juce::Rectangle<float> r, const FixSettings& fx, juce::Colour c)
    {
        g.setColour (colours::background);
        g.fillRect (r);
        const float mid = r.getCentreY(), range = 8.0f;
        g.setColour (colours::border);
        g.drawHorizontalLine ((int) mid, r.getX(), r.getRight());
        juce::Path p;
        for (int i = 0; i <= 40; ++i)
        {
            const float f = 20.0f * std::pow (1000.0f, (float) i / 40.0f);
            const float db = juce::jlimit (-range, range, fx.responseDb (f, 1.0f, true));
            const float x = freqToX (f, r.getX(), r.getWidth()), y = mid - db / range * (r.getHeight() * 0.5f - 1);
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        g.setColour (c);
        g.strokePath (p, juce::PathStrokeType (1.5f));
    }

    void EqCurve::paint (juce::Graphics& g)
    {
        noteRepaint();
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        const int w = juce::jmax (1, (int) (getWidth() * scale)), h = juce::jmax (1, (int) (getHeight() * scale));
        if (cache.isNull() || cache.getWidth() != w || cache.getHeight() != h)
        {
            cache = juce::Image (juce::Image::ARGB, w, h, true);
            juce::Graphics ig (cache);
            ig.addTransform (juce::AffineTransform::scale (scale));
            auto r = getLocalBounds().toFloat();
            ig.setColour (colours::background); ig.fillRect (r);
            const float range = 8.0f, mid = r.getCentreY();
            if (showGrid)
            {
                ig.setColour (colours::border);
                for (float f : { 100.0f, 1000.0f, 10000.0f }) ig.drawVerticalLine ((int) freqToX (f, r.getX(), r.getWidth()), r.getY(), r.getBottom());
                ig.setFont (font (10.0f));
                ig.setColour (colours::textFaint);
                ig.drawText ("100", juce::Rectangle<float> (freqToX (100, 0, r.getWidth()) + 2, r.getBottom() - 12, 30, 12), juce::Justification::left);
                ig.drawText ("1k", juce::Rectangle<float> (freqToX (1000, 0, r.getWidth()) + 2, r.getBottom() - 12, 30, 12), juce::Justification::left);
                ig.drawText ("10k", juce::Rectangle<float> (freqToX (10000, 0, r.getWidth()) + 2, r.getBottom() - 12, 30, 12), juce::Justification::left);
                ig.drawText ("+8 dB", juce::Rectangle<float> (2, 1, 40, 12), juce::Justification::left);
                ig.drawText ("-8 dB", juce::Rectangle<float> (2, r.getBottom() - 24, 40, 12), juce::Justification::left);
            }
            ig.setColour (colours::border.brighter (0.2f));
            ig.drawHorizontalLine ((int) mid, r.getX(), r.getRight());
            juce::Path p;
            for (int i = 0; i <= 120; ++i)
            {
                const float f = 20.0f * std::pow (1000.0f, (float) i / 120.0f);
                const float db = juce::jlimit (-range, range, fixes.responseDb (f, 1.0f, true));
                const float x = freqToX (f, r.getX(), r.getWidth()), y = mid - db / range * (r.getHeight() * 0.5f - 2);
                if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
            }
            ig.setColour (colours::accent);
            ig.strokePath (p, juce::PathStrokeType (2.0f));
        }
        g.drawImage (cache, getLocalBounds().toFloat());
    }
}
