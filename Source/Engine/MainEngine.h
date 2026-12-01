#pragma once

#include <atomic>
#include <deque>
#include <memory>
#include <functional>
#include <juce_audio_formats/juce_audio_formats.h>
#include "../Core/AnalysisThread.h"
#include "../Core/Dsp.h"
#include "../Comms/Registry.h"
#include "Common.h"
#include "MainTypes.h"

namespace maskmap
{
    struct LaneResponse;
    class Matcher;

    /** Everything a MaskMap instance does in Main mode (Parts C, D and E).
        Created only when an instance is switched to Main, so Sends stay light.
        It NEVER changes the master-bus audio. */
    class MainEngine final : public AnalysisClient
    {
    public:
        //== Data shared with the analysis + matcher (bg thread only) ==========
        struct RecentFrame
        {
            float timeSec = 0;
            double masterMs = 0;
            BandArray masterDb {};
            bool silent = true;
            uint64_t laneMask = 0;
            std::array<std::array<uint8_t, kNumBands>, kMaxLanes> pre {};  // pre-fix, 0.5 dB steps
        };

        static uint8_t quant (float db) noexcept   { return (uint8_t) std::clamp ((int) std::lround ((db + 120.0f) * 2.0f), 0, 255); }
        static float unquant (uint8_t q) noexcept   { return q * 0.5f - 120.0f; }

        struct Host
        {
            std::function<void()> lostMainRole;      // another instance took over (called on bg thread)
            std::function<void()> resultsChanged;    // new results published (bg thread)
        };

        MainEngine (Host host, uint64_t token);
        ~MainEngine() override;

        // Message thread
        void prepare (double sampleRate, int maxBlock);
        void activate();
        void deactivate();

        // Audio thread
        void processAudio (const juce::AudioBuffer<float>& buffer, int numChannels, const PlayInfo&) noexcept;

        // Background thread
        void runAnalysis() override;

        // Results (any thread)
        std::shared_ptr<const MainResults> getResults() const;

        //== Commands (message thread) =========================================
        void loadReference (int slot, const juce::File& file);
        void removeReference (int slot);
        void setLiveMode (bool live);
        void startCapture();
        void stopCapture();
        void addMarker (const juce::String& name);
        void renameMarker (int index, const juce::String& name);
        void removeMarker (int index);
        void suggestSections();
        void selectSection (int index);                  // -1 = whole song

        void startMatching (MatchKind kind);
        void stopMatching();
        void undo (MatchKind kind);
        void backOneRound();
        void setCompareBefore (bool before);

        void setEco (bool on);
        void setIncludeOptional (bool on);

        juce::ValueTree getState() const;
        void setState (const juce::ValueTree&);

        //== Heatmap history (message thread reads, under the history lock) ====
        struct HistoryAccess
        {
            const MainEngine& e;
            juce::ScopedLock lock;
            explicit HistoryAccess (const MainEngine& engine) : e (engine), lock (engine.historyLock) {}
            int capacity() const;
            int64_t newestSlot() const;               // timeline slot (0.1 s units), -1 if none
            bool hasSlot (int64_t slot) const;
            /** level/clash bytes for a lane (31 values each), nullptr if none. */
            const uint8_t* level (int lane, int64_t slot) const;
            const uint8_t* clash (int lane, int64_t slot) const;
            bool laneHasData (int lane) const;
        };
        uint32_t getHistoryChangeCounter() const noexcept { return historyCounter.load(); }

        // debug / tests
        std::atomic<int64_t> framesAnalysed { 0 }, framesSkipped { 0 };
        void forceResultsUpdate();                   // tests
        double getPlayedSeconds() const;

        // Public for tests and the matcher
        struct Lane
        {
            juce::String uuid, name;
            std::optional<juce::Colour> colour;
            Instrument kind = Instrument::Unknown, nameKind = Instrument::Unknown;
            int slot = -1;
            uint64_t owner = 0;
            uint32_t lastCounter = 0;
            bool alive = false, bypassed = false;
            BandArray latestPre {};
            bool latestSilent = true;
            int64_t latestRecvMs = 0;
            FixSettings fix;
            std::vector<uint8_t> histLevel, histClash;   // history (allocated on first use)
        };

    private:
        friend class Matcher;
        struct RefJob;

        // bg thread helpers
        void syncRoleAndSettings();
        void discoverTracks();
        void readMasterAudio();
        void onMasterFrame (double timeSec, double masterMs, const std::array<double, kNumBands>& masterPow, bool silent);
        void writeHistory (int64_t slot, const RecentFrame&);
        void updateTriggers();
        void runReferenceJobs (double budgetMs);
        void computeResults();
        void publish (std::unique_ptr<MainResults>);
        void matchingTick();
        void writeFixesToSends();

        Host host;
        uint64_t token;

        mutable juce::CriticalSection engineLock;     // bg pass + message-thread commands (never audio)
        mutable juce::CriticalSection historyLock;    // heatmap history
        mutable juce::SpinLock resultsLock;
        std::shared_ptr<const MainResults> results;
        std::atomic<bool> active { false };
        std::atomic<uint32_t> historyCounter { 0 };

        // ---- audio -> bg ----
        SampleFifo fifo;
        std::atomic<double> blockTimeline { 0 };
        std::atomic<bool> playing { false };
        std::atomic<bool> signalPresent { false };
        std::atomic<int64_t> stoppedSince { 0 };

        // ---- master analysis (bg) ----
        double sampleRate = 48000.0;
        int decimation = 1;
        double analysisRate = 48000.0;
        Decimator2 decA, decB;
        BiquadCoeffs kPre, kRlb;
        BiquadState kState[2][2];
        juce::AudioBuffer<float> pullBuf;
        std::vector<float> monoBuf, fftWindow, fftScratch;
        int fftFill = 0;
        std::array<double, kNumBands> framePow {};
        int frameFfts = 0;
        double frameMs = 0;
        int64_t frameSamples = 0, frameSamplesTarget = 4800;
        int64_t lastFrameWallMs = 0;

        // ---- lanes ----
        std::vector<Lane> lanes;

    private:
        std::vector<RecentFrame> recent;  // ring, 60 s
        int recentCount = 0, recentPos = 0;
        int framesSinceResults = 0;

        // profile (slowly-forgetting average of what's been heard, for matching)
        std::array<double, kNumBands> profMaster {};
        std::vector<std::array<double, kNumBands>> profPre, profPost;
        double profWeight = 0, heardSeconds = 0;
        LoudnessAccumulator liveLoudness;

        // ---- history (timeline-indexed) ----
        int histCapacityValue = 9000;
        std::vector<int64_t> histTag;
        std::vector<uint8_t> histMasterLevelArr;
        std::vector<float> histMasterMsArr;
        std::vector<uint16_t> histCapture;
        int64_t histNewest = -1;

        // ---- capture & sections ----
        bool liveMode = true, capturing = false, hasCapture = false;
        uint16_t captureGen = 0;
        float captureSeconds = 0;
        std::vector<Marker> markers;
        int selectedSection = -1;
        juce::StringArray previousCaptureVerdicts, previousCaptureIds;
        std::vector<Verdict> fixedVerdicts;

        // ---- references ----
        struct RefSlot
        {
            RefInfo info;
            Curve curve;
            std::unique_ptr<RefJob> job;
        };
        std::array<RefSlot, 3> refs;
        juce::AudioFormatManager formats;

        // ---- settings ----
        bool eco = true, includeOptional = false;
        double playedSeconds = 0;

        // ---- matching ----
        std::unique_ptr<Matcher> matcher;
        bool compareBefore = false;
        bool resultsDirty = true, captureJustFinished = false, lostNotified = false;
        std::vector<LaneResponse> cachedResp;
        bool respDirty = true;
        int64_t lastStopCheckMs = 0;
        int partialCounter = 0;
        std::atomic<int64_t> skippedSamples { 0 };
        int64_t lastSkipped = 0;
        uint64_t publishCounter = 0;
        void ensureResponses();
        double analysisMsAccum = 0, analysisWindowStart = 0, analysisMsPerSecond = 0;

        JUCE_DECLARE_NON_COPYABLE (MainEngine)

    public:
        // Accessors used by the analysis/matcher code
        const std::vector<Lane>& getLanes() const { return lanes; }
        std::vector<Lane>& getLanesMutable() { return lanes; }
        bool getReferenceCurve (Curve& out) const;
        const std::vector<RecentFrame>& getRecent() const { return recent; }
        int getRecentCount() const { return recentCount; }
        int getRecentPos() const { return recentPos; }
        const std::array<double, kNumBands>& getProfileMaster() const { return profMaster; }
        const std::vector<std::array<double, kNumBands>>& getProfilePre() const { return profPre; }
        const std::vector<std::array<double, kNumBands>>& getProfilePost() const { return profPost; }
        double getHeardSeconds() const { return heardSeconds; }
        bool isEco() const { return eco; }
        bool getIncludeOptional() const { return includeOptional; }
        const std::vector<Marker>& getMarkers() const { return markers; }
        int histCapacity() const { return histCapacityValue; }
        double histMasterMs (int idx) const { return histMasterMsArr[(size_t) idx]; }
        const uint8_t* histMasterLevel (int idx) const { return histMasterLevelArr.data() + (size_t) idx * kNumBands; }
        int64_t histTagAt (int idx) const { return histTag[(size_t) idx]; }
    };
}
