#pragma once

#include "Bands.h"
#include <vector>
#include <map>

namespace mm
{
/** One aligned moment in time: the band levels (dB) of every track (nullptr = track has no data). */
struct GridColumn
{
    juce::int64 index = 0;        // time grid index (50 ms steps on the host timeline)
    double time = 0;              // host time in seconds
    std::vector<const BandArray*> tracks;
};

struct ClashParams
{
    float significantRangeDb = 12.0f; // within 12 dB of the loudest track in the band
    float closeRangeDb = 6.0f;        // and within 6 dB of each other
    float floorDb = -80.0f;           // ignore bands quieter than this
    float ownRangeDb = 20.0f;         // ignore a track's bands more than this below its own loudest band (filter/FFT leakage)
    float mixRangeDb = 30.0f;         // ignore bands more than this below the loudest band in the whole frame
    double gridSeconds = 0.05;
    float minClashFraction = 0.08f;   // band must clash in at least this fraction of the window
    float intermittentRatio = 0.6f;   // clashing less than this fraction of the time either plays => "some of the time"
};

struct Section
{
    double start = 0, end = 0;
    juce::String name;
};

struct ClashRegion
{
    int trackA = -1, trackB = -1;  // indices into the track list (A is the louder one on average)
    int bandLo = 0, bandHi = 0;
    double score = 0;              // strength x duration fraction x ear sensitivity (x width)
    double clashSeconds = 0, bothActiveSeconds = 0, windowSeconds = 0; // bothActiveSeconds: time either track plays in this range
    float meanStrength = 0;
    float meanDiffDb = 0;          // level of A minus level of B in the clash cells
    bool intermittent = false;
    std::vector<std::pair<double, double>> spans;  // host-time spans where it happens
    juce::StringArray sections;    // section names it happens in (if markers exist)
    bool inAllSections = false;
    juce::String key;              // stable identifier e.g. "clash|<idA>|<idB>|5-6"

    double centreHz() const { return std::sqrt (bandCentres()[(size_t) bandLo] * bandCentres()[(size_t) bandHi]); }
    juce::String rangeText() const { return formatBandRange (bandLo, bandHi); }
};

/** True if this pair of tracks masks each other in one band/frame cell, given the loudest level in that band. */
inline bool isMaskingCell (float levelA, float levelB, float loudest, const ClashParams& p)
{
    if (levelA < p.floorDb || levelB < p.floorDb)
        return false;
    if (levelA < loudest - p.significantRangeDb || levelB < loudest - p.significantRangeDb)
        return false;
    return std::abs (levelA - levelB) <= p.closeRangeDb;
}

/** Detects masking between every pair of tracks and merges neighbouring bands/frames into regions.
    trackKeys are the stable ids used to build region keys. Results are sorted by score (worst first). */
std::vector<ClashRegion> detectClashes (const std::vector<GridColumn>& grid, const std::vector<juce::String>& trackKeys,
                                        const std::vector<Section>& sections, const ClashParams& params = {});

/** Fraction of each track's energy in each band over the given grid (0..1 per band, sums to 1 over tracks). */
std::vector<BandArray> energyShares (const std::vector<GridColumn>& grid, int numTracks);
} // namespace mm
