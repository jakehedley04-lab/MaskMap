#pragma once

#include "MainView.h"

namespace mm::ui
{
/** One lane per track: time on X, frequency on Y. Clash regions glow (hotter = worse).
    Mouse wheel zooms time, shift+wheel zooms frequency, drag pans, click selects a clash. */
class Heatmap : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit Heatmap (MainContext&);
    void snapshotChanged();
    void selectRegion (const juce::String& key);
    std::function<void (const juce::String&)> onRegionSelected;
    juce::String getSelectedRegion() const { return selectedRegion; }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    void timerCallback() override;
    void rebuildImages();
    juce::Rectangle<int> laneArea() const;
    float xForTime (double t) const;
    float yForBand (const juce::Rectangle<float>& lane, double band) const;

    struct Lane
    {
        juce::String key, name;
        juce::Colour colour;
        bool remote = false;
        juce::Image image;
    };
    struct HitBox
    {
        juce::Rectangle<float> box;
        juce::String key;
    };

    MainContext& ctx;
    std::vector<Lane> lanes;
    std::vector<HitBox> hits;
    double viewStart = 0, viewEnd = 20, latestTime = 0;
    bool followLive = true;
    bool imagesDirty = true;      // rebuild on the next visible timer tick
    double lastRebuildMs = 0;
    int bandLo = 0, bandHi = kNumBands - 1;
    juce::String selectedRegion;
    juce::Point<float> dragStart;
    double dragViewStart = 0, dragViewEnd = 0;
};
} // namespace mm::ui
