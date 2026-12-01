#pragma once

#include "Graphs.h"

namespace maskmap::ui
{
    /** The matching controls and live progress view (visible from both tabs). */
    class MatchingPanel final : public juce::Component
    {
    public:
        MatchingPanel();
        void update (const MainResults& r);

        std::function<void (MatchKind)> onStartStop;
        std::function<void (MatchKind)> onUndo;
        std::function<void()> onBackOneRound;
        std::function<void (bool before)> onCompare;

        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        juce::Label title, reason, status, score, barsCaption, chartCaption;
        juce::TextButton applyBtn { "Apply recommended fixes" }, balanceBtn { "Balance volumes" };
        FlatBar progress;
        MatchBars bars;
        ScoreChart chart;
        juce::TextButton tabTracks { "Changed tracks" }, tabLog { "Round log" };
        RowList tracksList, logList;
        juce::TextButton beforeBtn { "Before" }, afterBtn { "After" }, backBtn { "Back one round" },
                         undoFixesBtn { "Undo fixes" }, undoVolBtn { "Undo volumes" };
        bool running = false;
        MatchKind runningKind = MatchKind::none;
    };
}
