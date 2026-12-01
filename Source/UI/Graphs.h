#pragma once

#include "Widgets.h"

namespace maskmap::ui
{
    struct ShareInfo { juce::String name; juce::Colour colour; float share; };

    /** Reference curve vs mix curve (1/3-octave), difference shaded red
        (too much) or blue (too little). Grid is a cached image. */
    class OverlayGraph final : public juce::Component
    {
    public:
        void setData (const MainResults& r);
        void paint (juce::Graphics&) override;
        void resized() override { gridCache = {}; }
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override { if (hoverBand >= 0) { hoverBand = -1; repaint(); } }

    private:
        float yFor (float db, juce::Rectangle<float> r) const;
        juce::Rectangle<float> plotArea() const;

        bool hasRef = false, hasMix = false, hasBefore = false;
        BandArray ref {}, mix {}, before {};
        float lo = -40, hi = 0;
        std::vector<std::pair<std::array<float, kNumBands>, ShareInfo>> shares;
        int hoverBand = -1;
        juce::String signature;
        juce::Image gridCache;
    };

    /** The 7 summary bands as bars showing the difference from the reference. */
    class BandBars final : public juce::Component
    {
    public:
        void setData (const MainResults& r);
        void paint (juce::Graphics&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override { if (hover >= 0) { hover = -1; repaint(); } }
    private:
        bool valid = false;
        SummaryArray diff {};
        std::vector<std::pair<SummaryArray, ShareInfo>> shares;
        int hover = -1;
        juce::String signature;
    };

    /** Matching progress: where each band started (hollow) and is now (solid). */
    class MatchBars final : public juce::Component
    {
    public:
        void setData (const MatchStatus& m, bool hasRef, const SummaryArray& liveDiff);
        void paint (juce::Graphics&) override;
    private:
        bool hasStart = false, valid = false;
        SummaryArray start {}, now {};
        juce::String signature;
    };

    /** "How close" score, one point per round. */
    class ScoreChart final : public juce::Component
    {
    public:
        void setData (const std::vector<float>& scores);
        void paint (juce::Graphics&) override;
    private:
        std::vector<float> scores;
    };
}
