#pragma once

#include "Widgets.h"

class MaskMapProcessor;

namespace maskmap::ui
{
    /** The compact window shown in Send mode (A2). Nothing animates: the
        activity light is on/off and the EQ curve is drawn once per change. */
    class SendPanel final : public juce::Component, private juce::Timer
    {
    public:
        explicit SendPanel (MaskMapProcessor&);
        void refresh();
        std::function<void()> onSetAsMain;

        void paint (juce::Graphics&) override;
        void resized() override;
        void visibilityChanged() override { updateTimer(); }
        void parentHierarchyChanged() override { updateTimer(); }

    private:
        void timerCallback() override;
        void updateTimer() { if (isShowing()) startTimerHz (4); else stopTimer(); }

        MaskMapProcessor& processor;
        juce::Label trackCaption, trackName, statusCaption, statusText, statusHint, fixesCaption, changes;
        juce::TextButton setAsMain { "Set as Main" };
        EqCurve curve;
        std::optional<juce::Colour> trackColour;
        juce::Rectangle<int> swatchArea, lightArea;
        bool lightOn = false;
        int lastStatus = -1;
        FixSettings lastFixes; bool hasLastFixes = false;
    };
}
