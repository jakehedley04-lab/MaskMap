#pragma once

#include "../Core/MixAnalyser.h"
#include "../Core/FixEngine.h"
#include "../Comms/Registry.h"
#include "../Comms/SharedMemoryBridge.h"
#include <map>
#include <deque>

namespace mm
{
struct Marker
{
    double time = 0;
    juce::String name;
};

struct TrackStatus
{
    bool connected = true;      // can receive EQ (same process)
    bool passthrough = false;
    bool handEdited = false;
    bool hasUndo = false;
    bool eqFlat = true;
    juce::String eqDescription;
};

struct SectionResult
{
    Section section;
    Curve mix;
    SummaryArray diff {};
    EngineOutput out;
};

struct Snapshot
{
    double timestampMs = 0;
    bool liveMode = true, capturing = false, haveCapture = false;
    double captureSeconds = 0;
    double currentHostTime = 0;
    double integratedLufs = -200, shortTermLufs = -200;

    bool hasReference = false;
    Curve reference, mix;
    SummaryArray refSummary {}, mixSummary {}, diff {};
    BandArray bandDiff {};

    std::vector<TrackInfo> tracks;
    std::vector<TrackStatus> status;
    std::vector<ClashRegion> regions;
    EngineOutput out;
    std::vector<Section> sections;
    std::vector<SectionResult> sectionResults;
    double windowStart = 0, windowEnd = 0; // host time covered by the analysis
};

/** One lane of the heatmap. */
struct TrackHistory
{
    juce::uint32 runtimeId = 0;
    juce::String persistentId, name;
    juce::Colour colour;
    bool remote = false;
    std::map<juce::int64, BandArray> frames;              // 50 ms grid on the host timeline
    std::deque<std::pair<double, juce::int64>> arrivals;  // (wall ms, grid) for the live window
    double lastFrameMs = 0;
    juce::uint32 lastRemoteCounter = 0;
};

/** Everything Main mode needs at run time. Only exists while the instance is in Main mode. */
class MainEngine : private juce::Thread
{
public:
    static constexpr double kGridSeconds = 0.05;
    static constexpr double kLiveSeconds = 10.0;

    MainEngine (std::shared_ptr<Registry> registry, Registry::Owner owner);
    ~MainEngine() override;

    // ---- audio thread (lock-free)
    void pushAudio (const juce::AudioBuffer<float>& buffer, int numSamples, double hostTime, bool fromHost, double sampleRate) noexcept;

    // ---- message thread
    void setReferences (const std::vector<Curve>& refs);
    void setMarkers (const std::vector<Marker>& markers);
    void setLiveMode (bool live);
    void startCapture();
    void stopCapture();
    bool isCapturing() const { return capturing.load(); }
    double getCurrentHostTime() const { return currentHostTime.load(); }
    void clearDoneItems();

    std::shared_ptr<const Snapshot> getSnapshot() const;

    struct RecommendPlan
    {
        bool possible = false;
        juce::String reason;     // why not possible
        EqSettings plan;
        juce::String preview;    // plain words
        bool handEdited = false;
        juce::uint32 runtimeId = 0;
        juce::String trackKey, trackName;
    };
    RecommendPlan planFor (const juce::String& trackKey, bool discardHandEdits = false) const;
    void markApplied (const juce::String& trackKey);

    /** Heatmap access (UI thread). */
    void withHistory (const std::function<void (const std::vector<TrackHistory>&)>& fn) const;

    /** One pass of the worker (tests call this directly in manual mode). */
    void runOnce (bool forceSnapshot = false);

private:
    void run() override;
    void drainAudio();
    void drainSends();
    void readRemote();
    void computeSnapshot();
    std::vector<Section> buildSections (const std::vector<Marker>& markers) const;

    std::shared_ptr<Registry> registry;
    Registry::Owner owner;

    // audio FIFO (stereo)
    static constexpr int kFifoSize = 1 << 17;
    juce::AbstractFifo fifo { kFifoSize };
    std::array<std::vector<float>, 2> fifoBuf;
    struct AudioMarker { juce::int64 sampleIndex; double hostTime; double sampleRate; int numChannels; bool fromHost; };
    juce::AbstractFifo markerFifo { 1024 };
    std::vector<AudioMarker> markerBuf;
    juce::int64 samplesWritten = 0;

    // worker state
    MixAnalyser analyser;
    std::vector<AudioMarker> pendingMarkers;
    AudioMarker current { 0, 0, 0, 2, false };
    juce::int64 samplesRead = 0;
    std::array<std::vector<float>, 2> scratch;
    std::vector<TrackFrame> frameScratch;
    ipc::RemoteSendReader remoteReader;
    double lastRemoteScan = 0, lastSnapshotMs = 0, lastSnapshotCostMs = 0;
    size_t pendingHead = 0;              // first unconsumed entry of pendingMarkers
    bool newData = true;                 // worker only: something arrived since the last snapshot
    std::atomic<bool> settingsDirty { true }; // any thread: inputs to the snapshot changed

    mutable juce::CriticalSection historyLock;
    std::vector<TrackHistory> history;

    mutable juce::CriticalSection settingsLock;
    std::vector<Curve> references;
    std::vector<Marker> markers;
    std::atomic<bool> liveMode { true }, capturing { false };
    double captureStartClock = -1, captureEndClock = -1, captureStartMs = 0, captureEndMs = 0;
    std::atomic<bool> captureStartRequested { false }, captureStopRequested { false };
    std::atomic<double> currentHostTime { 0.0 };

    // fix memory (worker thread only)
    struct FixMemory { FixItem last; double scoreAtApply = -1; bool done = false; };
    std::map<juce::String, FixMemory> fixMemory;
    juce::StringArray appliedRequests; // trackKeys (guarded by settingsLock)
    std::atomic<bool> clearDoneRequested { false };
    std::vector<Verdict> previousCaptureVerdicts, currentCaptureVerdicts;
    bool captureJustStopped = false;

    FixEngine fixEngine, sectionEngine;

    mutable juce::SpinLock snapshotLock;
    std::shared_ptr<const Snapshot> snapshot = std::make_shared<Snapshot>();
};
} // namespace mm
