#pragma once

#include "../Core/BandAnalyser.h"
#include "../Eq/EqProcessor.h"
#include <juce_graphics/juce_graphics.h>
#include <memory>
#include <atomic>
#include <functional>

namespace mm
{
/** One analysis frame from a Send: 31 band levels stamped with the host timeline position. */
struct TrackFrame
{
    double time = 0;       // host timeline seconds (centre of the analysis window)
    bool timeFromHost = false;
    BandArray db {};
    float totalDb = kSilenceDb;
};

/** Main -> Send command (EQ settings, undo, pass-through). */
struct EqCommand
{
    enum class Type { ApplyRecommended, Undo, SetPassthrough, Reset };
    Type type = Type::ApplyRecommended;
    EqSettings settings;
    bool flag = false;
    int batchId = 0;
};

/** Send -> Main: what the Send's EQ currently looks like. */
struct SendPublishedState
{
    EqSettings eq;
    bool passthrough = false;
    bool handEdited = false;
    bool hasUndo = false;
    int lastBatchId = 0;
};

struct SendIdentity
{
    juce::String persistentId;
    juce::String name;
    juce::Colour colour { 0xff7f8fa6 };
    bool hasHostColour = false;
};

/** Implemented by Send processors: called on the registry worker thread to recompute EQ coefficients. */
class EqClient
{
public:
    virtual ~EqClient() = default;
    virtual void updateEqCoefficients() = 0;
};

/** Per-Send channel. The audio thread only ever touches pushAudio() / atomics (lock-free). */
class SendSlot
{
public:
    explicit SendSlot (juce::uint32 runtimeId);

    const juce::uint32 id;

    // ---- identity / published state (message & worker threads, guarded by a spin lock)
    void setIdentity (const SendIdentity&);
    SendIdentity getIdentity() const;
    void setPublished (const SendPublishedState&);
    SendPublishedState getPublished() const;

    // ---- audio thread (lock-free, no allocation)
    void pushAudio (const float* const* ch, int numCh, int numSamples, double hostTime, bool timeFromHost, double sampleRate) noexcept;
    void updateTriggerLevels (const float* const* ch, int numCh, int numSamples, double sampleRate) noexcept;

    std::atomic<float> meterDb { -100.0f };
    std::atomic<bool> hostBypassed { false };
    std::atomic<bool> triggerWanted { false };
    std::atomic<double> triggerWantedUntilMs { 0.0 };
    std::shared_ptr<TriggerLevels> trigger = std::make_shared<TriggerLevels>();

    // ---- Main -> Send commands (single producer: Main message thread; single consumer: Send message thread)
    bool postCommand (const EqCommand&);
    bool popCommand (EqCommand&);

    // ---- frames (producer: registry worker; consumer: Main engine under Registry::consumerLock)
    int popFrames (TrackFrame* dest, int max);
    TrackFrame getLatestFrame() const;
    double getLastFrameMs() const { return lastFrameMs.load(); }

    // ---- worker thread
    void runAnalysis();

private:
    struct Marker
    {
        juce::int64 sampleIndex = 0;
        double hostTime = 0;
        double sampleRate = 48000.0;
        bool fromHost = false;
    };

    mutable juce::SpinLock infoLock;
    SendIdentity identity;
    SendPublishedState published;

    static constexpr int kAudioFifoSize = 1 << 16;
    juce::AbstractFifo audioFifo { kAudioFifoSize };
    std::vector<float> audioBuf;
    juce::AbstractFifo markerFifo { 512 };
    std::vector<Marker> markerBuf;
    juce::int64 samplesWritten = 0; // audio thread

    // trigger detector state (audio thread)
    double lpState1 = 0, lpState2 = 0, lowEnv = 0, fullEnv = 0;

    // worker-only
    BandAnalyser analyser;
    std::vector<Marker> pendingMarkers;
    size_t pendingHead = 0; // index of the first unconsumed marker (avoids erase-from-front)
    Marker current;
    juce::int64 samplesRead = 0, analyserOffset = 0;
    std::vector<float> readScratch;

    static constexpr int kFrameFifoSize = 512;
    juce::AbstractFifo frameFifo { kFrameFifoSize };
    std::vector<TrackFrame> frameBuf;
    mutable juce::SpinLock latestLock;
    TrackFrame latest;
    std::atomic<double> lastFrameMs { 0.0 };

    juce::AbstractFifo cmdFifo { 32 };
    std::vector<EqCommand> cmdBuf;
};

/** Process-wide registry shared by every MaskMap instance in the same process. */
class Registry : private juce::Thread
{
public:
    ~Registry() override;
    static std::shared_ptr<Registry> getInstance();

    /** Tests: when true, no worker thread runs; call runWorkerOnce() by hand. */
    static void setManualMode (bool manual);
    static bool isManualMode();

    std::shared_ptr<SendSlot> addSend();
    void removeSend (juce::uint32 id);
    std::vector<std::shared_ptr<SendSlot>> getSends() const;
    std::shared_ptr<SendSlot> findSend (const juce::String& persistentId) const;
    bool isPersistentIdInUse (const juce::String& persistentId, juce::uint32 exceptId) const;

    // ---- Main tracking (one Main per process)
    using Owner = const void*;
    bool tryClaimMain (Owner);
    void forceClaimMain (Owner);       // handover: the previous Main is asked to step down
    void releaseMain (Owner);
    bool isMain (Owner) const;
    bool hasMain() const { return mainPresent.load(); }
    bool consumeDemoteRequest (Owner);
    std::atomic<bool> mainPresent { false };

    /** Main engine drains Send frames while holding this. */
    juce::CriticalSection consumerLock;

    // ---- EQ coefficient clients
    void addEqClient (EqClient*);
    void removeEqClient (EqClient*);

    /** One pass of the worker: Send analysis + EQ coefficient updates. */
    void runWorkerOnce();

    /** Wakes the worker early (e.g. after an EQ edit) so changes apply without waiting for the next poll. */
    void wakeWorker() { notify(); }

    std::atomic<int> sendListVersion { 0 };

private:
    Registry();
    void run() override;

    mutable juce::CriticalSection sendsLock, mainLock, clientsLock;
    std::vector<std::shared_ptr<SendSlot>> sends;
    std::vector<EqClient*> clients;
    Owner mainOwner = nullptr;
    std::vector<Owner> demoteRequests;
    juce::uint32 nextId = 1;
};
} // namespace mm
