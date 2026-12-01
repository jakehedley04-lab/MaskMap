#pragma once

#include <functional>
#include "Theme.h"
#include "../Core/FixTypes.h"

namespace maskmap::ui
{
    /** Counts repaints for the debug readout. */
    void noteRepaint();

    /** A scrollable list of wrapped text rows (verdicts, plan, log, tracks).
        Rebuilt only when its content changes. */
    class RowList final : public juce::Component
    {
    public:
        struct Row
        {
            juce::String text, subline, tag, link;
            juce::Colour colour = colours::text, dotColour = juce::Colours::transparentBlack;
            float progress = -1.0f;     // -1 = none
            bool tick = false, dim = false, highlight = false;
            int id = -1;
            std::optional<FixSettings> curve;   // small EQ curve on the right
        };

        RowList();
        void setRows (std::vector<Row> rows);
        void setEmptyText (const juce::String& t) { emptyText = t; }
        std::function<void (int id)> onLinkClicked;

        void resized() override;

    private:
        struct Content final : public juce::Component
        {
            RowList& owner;
            explicit Content (RowList& o) : owner (o) {}
            void paint (juce::Graphics&) override;
            void mouseUp (const juce::MouseEvent&) override;
            void mouseMove (const juce::MouseEvent&) override;
        };

        void layoutRows();
        juce::String signature() const;

        std::vector<Row> rows;
        std::vector<juce::Rectangle<int>> rowRects, linkRects;
        std::vector<juce::TextLayout> mainLayouts, subLayouts;
        juce::String emptyText, lastSignature;
        juce::Viewport viewport;
        Content content { *this };
        int lastWidth = -1;
    };

    /** Simple flat progress bar (no animation). */
    class FlatBar final : public juce::Component
    {
    public:
        void setValue (float v) { v = juce::jlimit (0.0f, 1.0f, v); if (std::abs (v - value) > 0.001f) { value = v; repaint(); } }
        void paint (juce::Graphics& g) override
        {
            noteRepaint();
            auto r = getLocalBounds().toFloat();
            g.setColour (colours::panelLight); g.fillRect (r);
            g.setColour (colour); g.fillRect (r.withWidth (r.getWidth() * value));
        }
        juce::Colour colour = colours::accent;
    private:
        float value = 0;
    };

    /** A track's total fix EQ curve, drawn once into a cached image. */
    class EqCurve final : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        void setFixes (const FixSettings& fx) { if (! hasFix || fx != fixes) { fixes = fx; hasFix = true; cache = {}; repaint(); } }
        void paint (juce::Graphics&) override;
        void resized() override { cache = {}; }
        bool showGrid = true;
    private:
        FixSettings fixes; bool hasFix = false;
        juce::Image cache;
    };

    /** Draws a small EQ curve straight into a rectangle (for list rows). */
    void drawMiniCurve (juce::Graphics& g, juce::Rectangle<float> r, const FixSettings& fx, juce::Colour c);

    float freqToX (float f, float x0, float w);
}
