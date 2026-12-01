#pragma once

#include <vector>
#include <optional>
#include <juce_core/juce_core.h>
#include <juce_graphics/juce_graphics.h>
#include "../Core/Bands.h"
#include "../Core/FixTypes.h"
#include "../Core/Instruments.h"

// Results the Main engine publishes for the window. Each publish is an
// immutable copy, so the window can read it without any locking.
namespace maskmap
{
    constexpr int kMaxLanes = 64;
    constexpr float kSignificantClash = 0.35f;   // clash score that counts as "significant"
    constexpr float kMinClash = 0.15f;           // below this, not worth mentioning
    constexpr float kBalancedDb = 1.5f;

    inline int severityOf (float diffDb)
    {
        const float a = std::abs (diffDb);
        const int s = a <= 1.5f ? 0 : (a <= 3.0f ? 1 : (a <= 6.0f ? 2 : 3));
        return diffDb >= 0 ? s : -s;
    }

    struct Marker { double timeSec = 0; juce::String name; bool suggested = false; };

    struct ClashRegion
    {
        juce::String id;
        int laneA = -1, laneB = -1;          // A = protected (being covered), B = the one covering (yields)
        int firstBand = 0, lastBand = 0;
        float score = 0;
        bool intermittent = false;
        std::vector<std::pair<float, float>> segments;   // timeline seconds
        juce::StringArray sections;
        bool significant() const { return score >= kSignificantClash; }
        int centreBand() const { return (firstBand + lastBand) / 2; }
    };

    struct TrackSummary
    {
        juce::String uuid, name;
        std::optional<juce::Colour> colour;
        Instrument kind = Instrument::Unknown;
        bool alive = false, bypassed = false;
        FixSettings fix;
        SummaryArray share {};       // share of the tracks' energy in each summary band (0..1)
        BandArray bandShare {};      // same per 1/3-octave band
        BandArray avgDb {};
        bool changedLastRound = false;
    };

    struct Verdict
    {
        juce::String id, text, subline;
        float score = 0;
        bool isClash = false, isHint = false, isFixed = false, isGood = false;
        int clashIndex = -1;         // "Show in MaskMap"
        int summaryBand = -1;
    };

    struct PlanMove
    {
        int lane = -1;
        FixType type = FixType::Bell;
        float freq = 1000, q = 1, expectedDb = 0;
        juce::String key;
        int triggerLane = -1;
    };

    struct PlanItem
    {
        juce::String id, text;
        bool optional = false, isClash = false, done = false;
        float impact = 0, progress = 0;
        int summaryBand = -1, clashIndex = -1;
        std::vector<PlanMove> moves;
    };

    struct RefInfo
    {
        juce::String name, error;
        float progress = -1.0f;   // -1 = empty slot, 0..1 analysing, 1 = ready
        float lufs = -120.0f;
        bool ready = false;
    };

    enum class MatchKind { none = 0, eq = 1, volume = 2 };

    struct MatchStatus
    {
        bool running = false, paused = false, finished = false;
        MatchKind kind = MatchKind::none, lastKind = MatchKind::none;
        int round = 0, maxRounds = 30;
        float scoreStart = 0, scoreNow = 0, secondsToNext = 0;
        std::vector<float> scoreHistory;
        SummaryArray startDiff {}, nowDiff {};
        bool hasStartDiff = false;
        juce::String stopMessage, summary;
        juce::StringArray log;           // newest first
        bool canBackRound = false, hasEqFixes = false, hasVolumeFixes = false;
        int summaryCounter = 0;          // bumps when a new summary popup is due
    };

    struct MainResults
    {
        uint64_t version = 0;

        // references
        std::array<RefInfo, 3> refs {};
        bool hasReference = false;
        Curve reference;

        // the mix
        bool mixValid = false;
        Curve mix, mixBefore;
        bool hasMixBefore = false;
        float mixLufs = -120.0f, refLufs = -120.0f;
        SummaryArray diff {};
        BandArray bandDiff {};

        // analysis mode
        bool liveMode = true, capturing = false, hasCapture = false;
        float captureSeconds = 0;
        std::vector<Marker> markers;
        int selectedSection = -1;
        double timelineSec = 0;
        bool playing = false;

        // tracks and findings
        std::vector<TrackSummary> tracks;
        int numAliveTracks = 0;
        std::vector<ClashRegion> clashes;
        std::vector<Verdict> verdicts;
        std::vector<PlanItem> plan;
        juce::String hint;

        // buttons
        bool canApply = false, canBalance = false;
        juce::String applyReason, balanceReason;
        MatchStatus match;
        bool compareBefore = false;

        // settings
        bool eco = true, includeOptional = false;

        // debug
        int64_t framesAnalysed = 0, framesSkipped = 0;
        double analysisMsPerSecond = 0;
    };
}
