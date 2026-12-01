#pragma once

#include <map>
#include "MainEngine.h"

namespace maskmap
{
    /** One 100 ms moment of the mix: master bands + each track's (post-fix) bands. */
    struct FrameData
    {
        float timeSec = 0;
        double masterMs = 0;
        BandArray masterDb {};
        bool silent = true;
        std::vector<BandArray> lane;      // post-fix dB per lane (kMinDb if absent)
    };

    class FrameSource
    {
    public:
        virtual ~FrameSource() = default;
        virtual int size() const = 0;
        virtual void get (int index, FrameData& out) const = 0;
    };

    /** How each lane's fixes change its sound (static curve + dynamic bands). */
    struct LaneResponse
    {
        BandArray staticDb {};
        struct Dyn { int triggerLane = -1; int triggerBand = 0; float threshold = -40; BandArray fullDb {}; };
        std::vector<Dyn> dynamic;
        bool any = false;
    };

    std::vector<LaneResponse> buildResponses (const std::vector<MainEngine::Lane>& lanes, const std::vector<FixSettings>& fixes);

    /** Recent-ring frames (pre-fix) with a given set of fixes applied. */
    class RecentSource final : public FrameSource
    {
    public:
        RecentSource (const MainEngine& e, int lastN, const std::vector<LaneResponse>& responses, int numLanes);
        int size() const override { return count; }
        void get (int index, FrameData& out) const override;
    private:
        const MainEngine& engine;
        const std::vector<LaneResponse>& resp;
        int count, numLanes;
    };

    /** Heatmap-history frames (already post-fix) for a set of slots. */
    class HistorySource final : public FrameSource
    {
    public:
        HistorySource (const MainEngine& e, std::vector<int64_t> slots, int numLanes);
        int size() const override { return (int) slots.size(); }
        void get (int index, FrameData& out) const override;
    private:
        const MainEngine& engine;
        std::vector<int64_t> slots;
        int numLanes;
    };

    struct CoreResult
    {
        bool valid = false;
        int frames = 0;
        std::array<double, kNumBands> mixPow {};
        Curve mix;
        float lufs = -120.0f;
        std::vector<std::array<double, kNumBands>> lanePow;
        std::vector<SummaryArray> share;
        std::vector<BandArray> bandShare;
        std::vector<BandArray> avgDb;
        std::vector<ClashRegion> clashes;
        // masking of protected tracks: mean (own - loudest other) per band, and who's loudest
        std::vector<BandArray> maskMargin;
        std::vector<std::array<int, kNumBands>> topMasker;
    };

    CoreResult analyseFrames (const FrameSource& src, const std::vector<MainEngine::Lane>& lanes,
                              const std::vector<Marker>& markers, bool clashesOnly = false);

    //== Shared fix-planning rules (used by the plan preview AND the matcher) ==
    namespace rules
    {
        bool lowsThin (const SummaryArray& diff);
        bool boostAllowed (int s, const SummaryArray& diff);
        bool skipHighCut (int s, const SummaryArray& diff);     // top end bright only because lows are thin
        bool isHighBand (int s);                                // Presence / Air
        float minShareFor (int s, bool over);
        float protectedWeight (bool over);

        struct BandChoice { FixType type; float freq; float q; juce::String key; };
        BandChoice tonalBand (int s, Instrument kind, const BandArray& bandDiff, bool over);
        float limitLow (int s, Instrument kind);    // most negative total
        float limitHigh (Instrument kind);          // most positive total

        /** Spread a change of 'targetDb' (mix level in one band) across tracks
            in proportion to their weights. fractions = each track's share of
            the mix power in that band. Returns per-track dB changes. */
        std::vector<float> distribute (const std::vector<float>& fractions, const std::vector<float>& weights, float targetDb);

        float clashImpact (const ClashRegion& c);
        float tonalImpact (int s, float diff);
        juce::String dbText (float db);
    }

    struct FindingsInput
    {
        const CoreResult* core = nullptr;
        const Curve* reference = nullptr;               // nullptr if none
        const std::vector<MainEngine::Lane>* lanes = nullptr;
        bool includeOptional = false;
        const std::map<juce::String, float>* startExcess = nullptr;  // matching progress
        int numAlive = 0;
    };

    void buildFindings (const FindingsInput& in, std::vector<Verdict>& verdicts, std::vector<PlanItem>& plan);
    float currentExcessFor (const PlanItem& item, const CoreResult& core, const Curve* ref);
}
