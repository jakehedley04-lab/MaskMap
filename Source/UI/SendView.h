#pragma once

#include "EqDisplay.h"

namespace mm::ui
{
/** Compact Send-mode window: track name, meter, connection status and the EQ screen. */
class SendView : public juce::Component, private juce::Timer
{
public:
    explicit SendView (MaskMapProcessor&);
    ~SendView() override;
    void paint (juce::Graphics&) override;
    void resized() override;

    std::function<void()> onSetAsMain;

private:
    void timerCallback() override;
    void refreshBandControls();
    void pushBandEdit();
    void selectBand (int b);

    MaskMapProcessor& proc;
    juce::Label nameLabel { {}, "Track" }, statusLabel, eqSummary, bandTitle;
    juce::TextEditor nameEditor;
    juce::TextButton setAsMainButton { "Set as Main" }, passButton { "Pass-through" }, resetButton { "Reset" };
    EqDisplay display;

    std::array<juce::TextButton, kNumEqBands> bandButtons;
    juce::ToggleButton bandOn { "On" };
    juce::ComboBox typeBox, triggerBox;
    juce::Slider freqSlider, gainSlider, qSlider, threshSlider;
    juce::Label freqLabel { {}, "Frequency" }, gainLabel { {}, "Gain" }, qLabel { {}, "Width (Q)" },
        threshLabel { {}, "Threshold" }, triggerLabel { {}, "Triggered by" };
    std::vector<std::pair<juce::String, juce::String>> triggerChoices;
    int selected = 0;
    bool updating = false;
    float meter = -100.0f;
    juce::Rectangle<int> meterArea, swatchArea;
};
} // namespace mm::ui
