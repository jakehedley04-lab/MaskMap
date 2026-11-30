#pragma once

#include "LookAndFeel.h"
#include "../Plugin/PluginProcessor.h"

namespace mm::ui
{
/** EQ curve over the track's live spectrum. Drag points for frequency/gain, scroll for width (Q),
    double-click empty space to add a band, double-click a point to switch it off. */
class EqDisplay : public juce::Component, private juce::Timer
{
public:
    explicit EqDisplay (MaskMapProcessor&);

    std::function<void (int)> onSelectBand;
    int getSelectedBand() const { return selected; }
    void setSelectedBand (int b) { selected = b; repaint(); }

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMove (const juce::MouseEvent&) override;

    static constexpr float kDbRange = 15.0f;

private:
    void timerCallback() override;
    juce::Rectangle<float> plotArea() const;
    float xForFreq (double f) const;
    double freqForX (float x) const;
    float yForDb (double db) const;
    double dbForY (float y) const;
    juce::Point<float> handlePos (const EqBand&) const;
    int hitTest (juce::Point<float>) const;

    void rebuildStaticCurve (juce::Rectangle<float> r, double sr);
    static bool sameBands (const EqSettings&, const EqSettings&);

    MaskMapProcessor& proc;
    EqSettings cached;
    BandArray spectrum {};

    // Summed response of the static (non-dynamic) bands, one value per curve step.
    // Only recomputed when the bands, size or sample rate change, not on every frame.
    std::vector<float> staticDb;
    EqSettings staticFor;
    juce::Rectangle<float> staticRect;
    double staticRate = 0;
    bool staticValid = false;

    // what was last painted, so idle frames can skip repainting
    std::array<float, kNumEqBands> lastDynGain {};
    bool lastPass = false;
    int selected = -1, dragging = -1, hover = -1;
};
} // namespace mm::ui
