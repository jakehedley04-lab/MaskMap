#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>
#include <atomic>
#include "MaskMapMode.h"
#include "Engine/SendEngine.h"
#include "Engine/MainEngine.h"

//==============================================================================
/** The MaskMap plugin: one plugin, two modes.
      - Send (default): on a track. Streams the track's sound to the Main and
        applies the fixes the Main sends it.
      - Main: on the master bus. Analyses, compares with references, finds
        clashes and runs "Apply recommended fixes" / "Balance volumes".
        Never changes the master-bus audio.

    Thread rules: processBlock() never allocates, locks or touches files.
    Mode changes happen on the message thread; the audio thread only reads
    atomics. */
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
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;
    using AudioProcessor::processBlockBypassed;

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

    //== Track identity ==========================================================
    void updateTrackProperties (const TrackProperties& properties) override;

    struct TrackInfo
    {
        juce::String hostName, manualName;
        std::optional<juce::Colour> colour;

        juce::String displayName() const
        {
            if (hostName.isNotEmpty())   return hostName;
            if (manualName.isNotEmpty()) return manualName;
            return "Unnamed track";
        }
        juce::String nameForMain() const { return hostName.isNotEmpty() ? hostName : manualName; }
    };

    TrackInfo getTrackInfo() const;
    void setManualTrackName (const juce::String& name);

    //== Mode ====================================================================
    maskmap::Mode getMode() const noexcept { return mode.load (std::memory_order_acquire); }

    /** Message thread. Returns false (and changes nothing) if switching to
        Main while another live Main exists and takeOver is false. */
    bool setMode (maskmap::Mode newMode, bool takeOver = false);

    bool anotherMainExists() const;
    bool consumeLostMainRoleNotice() { return lostMainRole.exchange (false); }

    //== Engines =================================================================
    maskmap::SendEngine& getSendEngine() noexcept { return send; }
    maskmap::MainEngine* getMainEngine() noexcept { return mainOwner.get(); } // message thread only

    //== Window sizes per mode ===================================================
    juce::Point<int> getEditorSize (maskmap::Mode m) const;
    void setEditorSize (maskmap::Mode m, juce::Point<int> size);

    //== The one host-automatable parameter =====================================
    juce::AudioProcessorValueTreeState parameters;
    static constexpr const char* fixesOnParamID = "fixesOn";

    //== Debug readout (G7) ======================================================
    std::atomic<float> cpuPercent { 0.0f };
    static std::atomic<int64_t> repaintCount;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    maskmap::PlayInfo readPlayhead (int numSamples) noexcept;
    void handleLostMainRole();

    std::atomic<maskmap::Mode> mode { maskmap::Mode::Send };

    mutable juce::CriticalSection trackInfoLock; // never taken on the audio thread
    TrackInfo trackInfo;

    maskmap::SendEngine send;
    uint64_t mainToken = maskmap::Registry::makeToken();
    std::unique_ptr<maskmap::MainEngine> mainOwner;
    std::atomic<maskmap::MainEngine*> mainPtr { nullptr };
    std::atomic<bool> audioBusy { false };
    juce::ValueTree savedMainState;
    std::atomic<bool> lostMainRole { false };

    std::atomic<float>* fixesOnParam = nullptr;
    double currentRate = 48000.0;
    int currentBlock = 512;
    int64_t sampleCounter = 0;

    std::atomic<int> sendEditorW { 420 }, sendEditorH { 470 };
    std::atomic<int> mainEditorW { 1280 }, mainEditorH { 800 };

    JUCE_DECLARE_WEAK_REFERENCEABLE (MaskMapProcessor)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MaskMapProcessor)
};
