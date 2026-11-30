#pragma once

#include "Collision.h"
#include "Instruments.h"
#include "Phrases.h"
#include "../Eq/EqTypes.h"
#include <juce_graphics/juce_graphics.h>

namespace mm
{
struct TrackInfo
{
    juce::String key;           // persistent id of the Send
    juce::uint32 runtimeId = 0; // registry id
    juce::String name;
    juce::Colour colour { 0xff8888aa };
    Instrument instrument = Instrument::Unknown;
    BandArray avgDb {};         // average band levels over the analysis window
    bool connected = true;      // can receive EQ from the Main
};

/** One EQ move on one track; the Recommended button turns these into EQ bands. */
struct EqMove
{
    int track = -1;
    BandType type = BandType::Bell;
    float freq = 1000.0f, gain = 0.0f, q = 0.9f;
    bool dynamic = false;
    int triggerTrack = -1;     // dynamic side-chain trigger (index into tracks), -1 = self
    float threshold = -30.0f;
    juce::String moveKey;      // identical moves shared by several items are de-duplicated by key
};

enum class ItemKind { Balance, Clash, Masked, Crowding };

struct FixItem
{
    juce::String key;
    ItemKind kind = ItemKind::Balance;
    juce::String text;
    double score = 0;
    bool optional = false;
    bool done = false;
    bool dynamicSuggested = false;
    int summaryBand = -1;
    juce::String regionKey;
    std::vector<EqMove> moves;
    std::vector<int> tracks;   // tracks named by the item
};

struct Verdict
{
    juce::String key;
    juce::String headline, practical;
    double score = 0;
    Severity severity = Severity::Balanced;
    bool trackLevel = false;
    bool fixed = false;
    bool positive = false;     // the "you're close" message
    juce::String regionKey;    // for "Show in MaskMap"
    juce::String fixKey;       // for the Recommended button
    std::vector<int> tracks;
    int summaryBand = -1;
};

struct EngineInput
{
    std::vector<TrackInfo> tracks;
    std::vector<ClashRegion> regions;
    bool hasReference = false;
    bool mixValid = false;
    SummaryArray diff {};      // mix minus reference, per summary band (dB)
    BandArray bandDiff {};
    bool captureMode = false;
};

struct EngineOutput
{
    std::vector<FixItem> fixes;     // ranked, biggest expected improvement first
    std::vector<Verdict> verdicts;  // same scores/order as the fixes
    std::array<std::vector<std::pair<int, float>>, kNumSummaryBands> summaryShares; // (track, share) sorted
    std::array<std::vector<std::pair<int, float>>, kNumBands> bandShares;
    bool showNoSendsHint = false;
};

/** Turns analysis into fix-list items and plain-English verdicts using one shared scoring. */
class FixEngine
{
public:
    EngineOutput build (const EngineInput& in);

    /** Combines moves for one track into at most 8 gentle EQ bands (+-6 dB cap), merged on top of `base`. */
    static EqSettings planForTrack (const std::vector<FixItem>& fixes, int track, const std::vector<TrackInfo>& tracks,
                                    const EqSettings& base);

    static double balanceScore (int summaryBand, float diff);

private:
    PhraseRotator rotator;
};

juce::String displayName (const TrackInfo&);
} // namespace mm
