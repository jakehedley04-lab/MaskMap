#pragma once

#include <map>
#include <deque>
#include <tuple>
#include "MainEngine.h"
#include "Analysis.h"

namespace maskmap
{
    /** "Apply recommended fixes" and "Balance volumes" (Part E, Milestone 4b).
        Runs on the shared background thread, inside the Main engine's lock.

        Each round: predict the current mix from what MaskMap has heard
        (each track's pre-fix sound + its current fixes + whatever on the
        master isn't coming from a Send), measure how far it is from the
        reference and how bad the clashes are, then make small changes:
        never more than 0.5 dB per band per track per round. */
    class Matcher
    {
    public:
        explicit Matcher (MainEngine& engine);

        void start (MatchKind kind);
        void stop (const juce::String& message);
        void onFrame (double seconds);          // called for every 100 ms analysed while playing
        void noteStopped (bool stopped) { paused = stopped; }
        void undo (MatchKind kind);
        void backOneRound();

        MatchStatus getStatus() const;
        const std::map<juce::String, float>* getStartExcess() const { return running ? &startExcess : nullptr; }

        /** Loudness (dB) of the mix with fixes minus without: used to make
            "Before" just as loud as "After". */
        float compareGainDb() const;

        bool isRunning() const { return running; }
        bool heardEnough() const;
        bool hasStartCurve() const { return hasBefore; }
        const Curve& getStartCurve() const { return beforeCurve; }
        std::vector<int> getChangedLanes() const { return changedLastRound; }

        // Exposed for tests
        struct Model
        {
            int n = 0;
            std::vector<std::array<double, kNumBands>> pre;
            std::array<double, kNumBands> unaccounted {};
            mutable std::map<std::tuple<int, int, int>, float> dutyCache;
        };
        Model buildModel() const;
        std::array<double, kNumBands> predictMix (const Model&, const std::vector<FixSettings>&) const;
        std::vector<std::array<double, kNumBands>> predictLanes (const Model&, const std::vector<FixSettings>&) const;
        static float closeness (const SummaryArray* diff, const std::vector<ClashRegion>& clashes, bool includeTonal, bool includeClashes);
        void runRoundNow();   // tests

    private:
        struct Change
        {
            int lane = -1;
            juce::String key;
            FixType type = FixType::Bell;
            float freq = 1000, q = 1, delta = 0, lo = kMaxCutDb, hi = kMaxBoostDb;
            int triggerLane = -1;
            float triggerFreq = 0, threshold = -40;
        };

        void doRound();
        int reliefStep (const Model&, std::vector<FixSettings>& next, const std::vector<FixSettings>& cur, const SummaryArray& diff);
        std::vector<Change> eqChanges (const Model&, const std::vector<FixSettings>&, const SummaryArray& diff, bool haveRef, const std::vector<ClashRegion>&);
        bool volumeStep (const Model&, std::vector<FixSettings>& fixes, const SummaryArray& diff);
        static bool applyChange (FixSettings& fx, const Change& c, const std::vector<MainEngine::Lane>& lanes);
        void addMakeup (const Model&, std::vector<FixSettings>& next, const std::vector<FixSettings>& prev, const std::vector<int>& changedLanes, const SummaryArray& diff, bool haveRef);
        void capPerRound (std::vector<FixSettings>& next, const std::vector<FixSettings>& prev);
        float brightnessDb (const std::array<double, kNumBands>& mix) const;
        float clarityDb (const Model&, const std::vector<FixSettings>&, int lane) const;
        SummaryArray diffFor (const std::array<double, kNumBands>& mix) const;
        std::vector<ClashRegion> detectClashes (const std::vector<FixSettings>&) const;
        float dutyFor (int triggerLane, int band, float threshold) const;
        float cachedDuty (const Model&, int triggerLane, int band, float threshold) const;
        float triggerThreshold (int lane, int band) const;
        juce::String remainingProblemText (const Model&, const std::vector<FixSettings>&, bool forVolume) const;
        juce::String buildSummary() const;
        void finish (const juce::String& message);
        std::vector<FixSettings> currentFixes() const;
        void commit (const std::vector<FixSettings>& next, int numChanges, const juce::String& logLine);

        MainEngine& engine;
        bool running = false, paused = false, finished = false;
        MatchKind kind = MatchKind::none, lastKind = MatchKind::none;
        int round = 0, noImprove = 0, totalChanges = 0, summaryCounter = 0;
        double sinceRound = 0;
        float bestScore = 0, scoreStart = 0, scoreNow = 0;
        std::vector<float> scoreHistory;
        SummaryArray startDiff {}, nowDiff {};
        bool hasStartDiff = false, hasBefore = false, harshStart = false;
        float startBrightness = 0;
        Curve beforeCurve;
        std::map<juce::String, float> startExcess;
        std::deque<std::vector<FixSettings>> history;     // last 30 rounds
        std::vector<FixSettings> runStart;
        std::vector<int> changedLastRound;
        juce::StringArray log;
        juce::String stopMessage, summary;
    };
}
