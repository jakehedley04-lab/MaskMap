#pragma once

#include "Parameters.h"
#include "../Comms/Registry.h"
#include "../Comms/SharedMemoryBridge.h"
#include "../Main/MainEngine.h"
#include "../Main/ReferenceLoader.h"
#include <juce_audio_processors/juce_audio_processors.h>

namespace mm
{
class MaskMapProcessor : public juce::AudioProcessor,
                         public EqClient,
                         private juce::Timer
{
public:
    enum class Mode { Send = 0, Main = 1 };
    enum class Connection { Connected, NoMain, NotConnected };

    MaskMapProcessor();
    ~MaskMapProcessor() override;

    // ---- AudioProcessor
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;
    using juce::AudioProcessor::processBlockBypassed;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "MaskMap"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;
    void updateTrackProperties (const TrackProperties&) override;

    // ---- mode
    Mode getMode() const noexcept { return (Mode) mode.load(); }
    enum class ModeResult { Done, MainAlreadyExists };
    /** Message thread. Switching to Main while another Main exists returns MainAlreadyExists (nothing changes). */
    ModeResult requestMode (Mode m);
    /** Message thread: become Main and ask the current Main to switch to Send. */
    void takeOverAsMain();
    juce::String takeNotice();
    std::atomic<int> modeChangeCounter { 0 };

    // ---- Send side
    Connection getConnection() const;
    juce::String getTrackName() const;
    juce::String getHostTrackName() const;
    juce::String getUserTrackName() const;
    void setUserTrackName (const juce::String&);
    juce::Colour getTrackColour() const;
    bool hasHostColour() const;
    float getMeterDb() const noexcept { return meterDb.load(); }
    BandArray getLiveSpectrum() const;

    EqSettings getEqSettings() const;              // parameters + per-band origin info
    void setBandFromUser (int band, const EqBand&);
    void setPassthrough (bool);
    bool getPassthrough() const;
    void resetEq();
    void undoRecommended();
    bool hasUndo() const;
    bool isHandEdited() const;
    float getDynamicGainDb (int band) const { return eq.getCurrentDynamicGainDb (band); }
    double getCurrentSampleRate() const { return currentSampleRate.load(); }
    juce::String getPersistentId() const;
    std::atomic<bool> editorOpen { false };
    std::vector<std::pair<juce::String, juce::String>> getOtherSends() const; // (persistentId, name) for trigger menus

    // ---- Main side
    MainEngine* getMainEngine() const { return mainEngine.get(); }
    struct Reference { juce::String name; Curve curve; };
    std::vector<Reference> getReferences() const;
    void addReference (const juce::String& name, const Curve& c);
    void removeReference (int index);
    ReferenceLoader& getLoader() { return loader; }
    juce::String takeLoaderError();
    std::vector<Marker> getMarkers() const;
    void addMarker (const juce::String& name, double time);
    void removeMarker (int index);
    bool getLiveMode() const { return liveMode.load(); }
    void setLiveMode (bool);

    MainEngine::RecommendPlan getPlan (const juce::String& trackKey, bool discardHandEdits = false) const;
    bool applyRecommended (const juce::String& trackKey, bool discardHandEdits, int batchId = 0);
    int applyAll (bool discardHandEdits);
    void undoTrack (const juce::String& trackKey);
    void undoAll();
    bool canUndoAll() const { return ! lastBatch.isEmpty(); }
    void setTrackPassthrough (const juce::String& trackKey, bool on);
    void setBypassAll (bool on);
    bool getBypassAll() const { return bypassAll.load(); }

    /** Timer work (registry commands, publishing, heartbeats). Public so tests can drive it. */
    void pump();

    // ---- EqClient (registry worker thread)
    void updateEqCoefficients() override;

    juce::AudioProcessorValueTreeState apvts;
    std::shared_ptr<Registry> registry;
    std::shared_ptr<SendSlot> getSlot() const { return slot; }

private:
    void timerCallback() override { pump(); }
    void enterSend();
    void leaveSend();
    void enterMain();
    void leaveMain();
    void applyEqSettings (const EqSettings& s, bool fromRecommended);
    void publishSendState();
    void ensureUniquePersistentId();
    void applyModeFromState (Mode requested);
    juce::ValueTree saveState() const;

    struct BandMeta
    {
        bool recommended = false;
        juce::String triggerId, triggerName;
    };

    params::RawParams raw;
    EqProcessor eq;

    std::atomic<int> mode { (int) Mode::Send };
    std::atomic<double> currentSampleRate { 48000.0 };
    std::atomic<float> meterDb { -100.0f };
    juce::int64 fallbackSamples = 0;

    // send slot handed to the audio thread
    std::shared_ptr<SendSlot> slot;
    std::atomic<SendSlot*> slotForAudio { nullptr };
    std::atomic<bool> audioUsingSlot { false };

    // main engine handed to the audio thread
    std::unique_ptr<MainEngine> mainEngine;
    std::atomic<MainEngine*> engineForAudio { nullptr };
    std::atomic<bool> audioUsingEngine { false };

    // EQ coefficient worker state
    juce::SpinLock metaLock;
    std::array<BandMeta, kNumEqBands> meta;
    EqSettings lastRecommended, undoSettings;
    bool undoAvailable = false;
    int lastBatchApplied = 0;
    EqSettings lastWorkerSettings;
    double lastWorkerRate = 0;
    bool workerHasPublished = false;
    std::vector<std::shared_ptr<TriggerLevels>> triggerKeepAlive;
    std::array<std::atomic<const TriggerLevels*>, kNumEqBands> audioTriggers {};
    double lastTriggerRefreshMs = 0;
    std::array<float, kNumEqBands * 6 + 1> nonRealtimeValues {};

    // identity
    mutable juce::SpinLock nameLock;
    juce::String persistentId, hostName, userName;
    juce::Colour hostColour { 0xff7f8fa6 };
    bool haveHostColour = false;
    juce::String notice;

    // connection (message thread)
    bool foreignMain = false;
    double lastForeignCheckMs = 0, lastHeartbeatMs = 0;
    ipc::RemoteSendWriter remoteWriter;
    std::atomic<bool> remoteMode { false };
    double lastRemoteFrameTime = -1e9;

    // Main-side state (kept while in Send mode so switching back restores it)
    mutable juce::CriticalSection mainStateLock;
    std::vector<Reference> references;
    std::vector<Marker> markers;
    std::atomic<bool> liveMode { true }, bypassAll { false };
    juce::StringArray lastBatch;
    int batchCounter = 0;
    ReferenceLoader loader;
    juce::String loaderError;

    JUCE_DECLARE_WEAK_REFERENCEABLE (MaskMapProcessor)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MaskMapProcessor)
};
} // namespace mm
