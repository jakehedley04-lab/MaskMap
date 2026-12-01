#include "SendPanel.h"
#include "../PluginProcessor.h"

namespace maskmap::ui
{
    SendPanel::SendPanel (MaskMapProcessor& p) : processor (p)
    {
        for (auto* l : { &trackCaption, &statusCaption, &fixesCaption })
        {
            styleLabel (*l, 12.0f, colours::textDim);
            addAndMakeVisible (*l);
        }
        trackCaption.setText ("Track", juce::dontSendNotification);
        statusCaption.setText ("Status", juce::dontSendNotification);
        fixesCaption.setText ("Changes on this track", juce::dontSendNotification);

        styleLabel (trackName, 17.0f, colours::text, true);
        trackName.setColour (juce::Label::textWhenEditingColourId, colours::text);
        trackName.setColour (juce::Label::backgroundWhenEditingColourId, colours::panel);
        trackName.onTextChange = [this] { processor.setManualTrackName (trackName.getText()); };
        addAndMakeVisible (trackName);

        styleLabel (statusText, 15.0f, colours::text);
        statusText.setTooltip ("Whether this track can talk to the Main MaskMap on your master bus.");
        addAndMakeVisible (statusText);
        styleLabel (statusHint, 12.0f, colours::textDim);
        addAndMakeVisible (statusHint);

        setAsMain.setTooltip ("Make this instance the Main. Use this only on your master bus.");
        setAsMain.onClick = [this] { if (onSetAsMain) onSetAsMain(); };
        addChildComponent (setAsMain);

        styleLabel (changes, 13.5f, colours::text);
        changes.setJustificationType (juce::Justification::topLeft);
        addAndMakeVisible (changes);
        addAndMakeVisible (curve);
        curve.setTooltip ("The total EQ change MaskMap has made on this track. Flat line = untouched.");

        refresh();
    }

    void SendPanel::refresh()
    {
        const auto info = processor.getTrackInfo();
        trackColour = info.colour;
        const bool hostGaveName = info.hostName.isNotEmpty();
        trackName.setEditable (! hostGaveName, ! hostGaveName, false);
        trackName.setTooltip (hostGaveName ? "The track name, taken from your DAW."
                                           : "Your DAW didn't share the track name. Double-click to type one.");
        if (! trackName.isBeingEdited())
            trackName.setText (hostGaveName || info.manualName.isNotEmpty() ? info.displayName() : "Double-click to name this track", juce::dontSendNotification);

        const auto fx = processor.getSendEngine().getFixes();
        if (! hasLastFixes || fx != lastFixes)
        {
            hasLastFixes = true;
            lastFixes = fx;
            curve.setFixes (fx);
            auto lines = fx.describe ([] (const juce::String& uuid)
            {
                auto& reg = Registry::get();
                Registry::Identity id;
                const int s = reg.findSlotByUuid (uuid);
                return s >= 0 && reg.readIdentity (s, id) ? id.name : juce::String ("another track");
            });
            changes.setText (lines.isEmpty() ? "No fixes applied. This track's audio is untouched." : lines.joinIntoString ("\n"), juce::dontSendNotification);
        }
        timerCallback();
        repaint();
    }

    void SendPanel::timerCallback()
    {
        auto& se = processor.getSendEngine();
        const bool on = se.isActivityOn();
        if (on != lightOn) { lightOn = on; repaint (lightArea); }

        const int st = (int) se.getStatus();
        if (st != lastStatus)
        {
            lastStatus = st;
            switch (se.getStatus())
            {
                case SendEngine::Status::connected:
                    statusText.setText ("Connected to Main", juce::dontSendNotification);
                    statusText.setColour (juce::Label::textColourId, colours::good);
                    statusHint.setText ("This track's sound is reaching the Main on your master bus.", juce::dontSendNotification);
                    setAsMain.setVisible (false);
                    break;
                case SendEngine::Status::noMain:
                    statusText.setText ("No Main found", juce::dontSendNotification);
                    statusText.setColour (juce::Label::textColourId, colours::warn);
                    statusHint.setText ("Set one MaskMap to Main on your master bus.", juce::dontSendNotification);
                    setAsMain.setVisible (true);
                    break;
                case SendEngine::Status::notConnected:
                default:
                    statusText.setText ("Not connected", juce::dontSendNotification);
                    statusText.setColour (juce::Label::textColourId, colours::over);
                    statusHint.setText ("MaskMap couldn't join the other instances (too many open?).", juce::dontSendNotification);
                    setAsMain.setVisible (false);
                    break;
            }
            resized();
        }

        const auto fx = se.getFixes();
        if (! hasLastFixes || fx != lastFixes) refresh();
    }

    void SendPanel::paint (juce::Graphics& g)
    {
        noteRepaint();
        g.fillAll (colours::background);
        g.setColour (colours::panel);
        g.fillRect (getLocalBounds().reduced (10));
        g.setColour (colours::border);
        g.drawRect (getLocalBounds().reduced (10), 1);
        g.setColour (trackColour.value_or (colours::lightOff));
        g.fillRect (swatchArea);
        g.setColour (lightOn ? colours::lightOn : colours::lightOff);
        g.fillEllipse (lightArea.toFloat());
    }

    void SendPanel::resized()
    {
        auto area = getLocalBounds().reduced (22);
        trackCaption.setBounds (area.removeFromTop (16));
        auto nameRow = area.removeFromTop (30);
        swatchArea = nameRow.removeFromLeft (8).withSizeKeepingCentre (8, 22);
        nameRow.removeFromLeft (8);
        lightArea = nameRow.removeFromRight (14).withSizeKeepingCentre (12, 12);
        trackName.setBounds (nameRow);

        area.removeFromTop (8);
        statusCaption.setBounds (area.removeFromTop (16));
        auto statusRow = area.removeFromTop (24);
        if (setAsMain.isVisible()) setAsMain.setBounds (statusRow.removeFromRight (110).reduced (0, 1));
        statusText.setBounds (statusRow);
        statusHint.setBounds (area.removeFromTop (18));

        area.removeFromTop (10);
        fixesCaption.setBounds (area.removeFromTop (16));
        curve.setBounds (area.removeFromTop (juce::jmin (110, area.getHeight() / 2)));
        area.removeFromTop (6);
        changes.setBounds (area);
    }
}
