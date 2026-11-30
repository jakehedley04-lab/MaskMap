#pragma once

#include "Heatmap.h"

namespace mm::ui
{
class MaskMapTab : public juce::Component, private juce::Timer
{
public:
    explicit MaskMapTab (MainContext&);
    void snapshotChanged();
    void selectRegion (const juce::String& key);
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateDetails();
    void updateBalance();
    void rebuildTrackRows();
    void rebuildFixRows();

    struct TrackRow : public juce::Component
    {
        TrackRow (MainContext&, const juce::String& key);
        void refresh();
        void paint (juce::Graphics&) override;
        void resized() override;
        MainContext& ctx;
        juce::String key, name, status;
        juce::Colour colour;
        bool connected = true;
        juce::TextButton recButton { "Recommended" }, passButton { "Pass-through" }, undoButton { "Undo" };
    };

    struct FixRow : public juce::Component
    {
        FixRow (MainContext&, const FixItem&);
        int heightForWidth (int w) const;
        void refresh();
        void paint (juce::Graphics&) override;
        void resized() override;
        MainContext& ctx;
        FixItem item;
        juce::TextButton recButton { "Recommended" }, showButton { "Show" };
    };

    MainContext& ctx;
    Heatmap heatmap;
    juce::Label summary, details, balance, tracksTitle { {}, "Tracks" }, fixesTitle { {}, "Fix list (biggest improvement first)" };
    juce::TextButton applyAll { "Apply all" }, undoAll { "Undo all" }, bypassAll { "Bypass all" }, clearDone { "Clear ticked" };
    juce::Viewport trackView, fixView;
    juce::Component trackContent, fixContent;
    juce::OwnedArray<TrackRow> trackRows;
    juce::OwnedArray<FixRow> fixRows;
    juce::StringArray trackKeys, fixKeys;
};
} // namespace mm::ui
