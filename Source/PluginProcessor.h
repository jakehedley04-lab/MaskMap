#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>
#include <atomic>
#include "MaskMapMode.h"

//==============================================================================
/** The MaskMap plugin. One plugin, two modes (Main on the master bus, Send on
    tracks). Milestone 1: audio passes through completely untouched in both
    modes, and the chosen mode is saved and restored with the session.

    Thread rules (Part G / F2):
      - processBlock() never allocates, locks or touches files.
      - Mode changes happen on the message thread; the audio thread only ever
        reads an atomic.
*/
class MaskMapProcessor final : public juce::AudioProcessor,
                               public juce::ChangeBroadcaster
{
public:
    MaskMapProcessor();
    ~MaskMapProcessor() override;

    //== Audio ===================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    //== Editor ==================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    //== Info ====================================================================
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override  { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override                               { return 1; }
    int getCurrentProgram() override                            { return 0; }
    void setCurrentProgram (int) override                       {}
    const juce::String getProgramName (int) override            { return {}; }
    void changeProgramName (int, const juce::String&) override  {}

    //== State ===================================================================
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //== Track identity (name/colour from the DAW) ===============================
    void updateTrackProperties (const TrackProperties& properties) override;

    struct TrackInfo
    {
        juce::String hostName;               // empty if the DAW didn't tell us
        juce::String manualName;             // typed in by the user
        std::optional<juce::Colour> colour;  // empty if the DAW didn't tell us

        juce::String displayName() const
        {
            if (hostName.isNotEmpty())   return hostName;   // the DAW's name wins
            if (manualName.isNotEmpty()) return manualName; // fallback typed by the user
            return "Unnamed track";
        }
    };

    TrackInfo getTrackInfo() const;
    void setManualTrackName (const juce::String& name);

    //== Mode =====================================================================
    maskmap::Mode getMode() const noexcept { return mode.load (std::memory_order_acquire); }

    /** Call from the message thread only. Any setup/teardown for a mode happens
        here (off the audio thread); the audio thread just sees the new value. */
    void setMode (maskmap::Mode newMode);

    //== Editor size per mode (remembered so the window comes back the same) ======
    juce::Point<int> getEditorSize (maskmap::Mode m) const;
    void setEditorSize (maskmap::Mode m, juce::Point<int> size);

    //== The one host-automatable parameter ======================================
    juce::AudioProcessorValueTreeState parameters;
    static constexpr const char* fixesOnParamID = "fixesOn";

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    std::atomic<maskmap::Mode> mode { maskmap::Mode::Send }; // new instances default to Send

    mutable juce::CriticalSection trackInfoLock; // never taken on the audio thread
    TrackInfo trackInfo;

    std::atomic<int> sendEditorW { 400 }, sendEditorH { 330 };
    std::atomic<int> mainEditorW { 960 }, mainEditorH { 640 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MaskMapProcessor)
};
