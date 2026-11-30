#include "Collision.h"
#include <algorithm>

namespace mm
{
namespace
{
struct PairBandStats
{
    int clashCount = 0, bothActive = 0;
    double strengthSum = 0, weightedSum = 0, diffSum = 0;
};
} // namespace

std::vector<ClashRegion> detectClashes (const std::vector<GridColumn>& grid, const std::vector<juce::String>& keys,
                                        const std::vector<Section>& sections, const ClashParams& p)
{
    std::vector<ClashRegion> out;
    const int numTracks = (int) keys.size();
    if (numTracks < 2 || grid.empty())
        return out;

    const int numPairs = numTracks * (numTracks - 1) / 2;
    auto pairIndex = [numTracks] (int a, int b) { return a * numTracks - a * (a + 1) / 2 + (b - a - 1); };

    std::vector<std::array<PairBandStats, kNumBands>> stats ((size_t) numPairs);
    // per pair, per band: which grid columns clash (as indices into grid)
    std::vector<std::array<std::vector<int>, kNumBands>> cells ((size_t) numPairs);
    // per column, per track: bit mask of the bands where the track is really playing
    std::vector<std::vector<juce::uint32>> presence (grid.size(), std::vector<juce::uint32> ((size_t) numTracks, 0u));

    std::vector<int> significant;
    significant.reserve ((size_t) numTracks);
    std::vector<float> trackPeak ((size_t) numTracks);

    // Masking is heard over ~100-200 ms: smooth every track's band levels over 3 grid frames (150 ms)
    // so single noisy analysis frames don't create or hide clashes.
    std::vector<std::vector<BandArray>> smoothed (grid.size(), std::vector<BandArray> ((size_t) numTracks));
    std::vector<GridColumn> smoothGrid (grid.size());
    for (int g = 0; g < (int) grid.size(); ++g)
    {
        smoothGrid[(size_t) g] = grid[(size_t) g];
        for (int t = 0; t < numTracks; ++t)
        {
            if (grid[(size_t) g].tracks[(size_t) t] == nullptr)
                continue;
            std::array<double, kNumBands> acc {};
            int n = 0;
            for (int k = g - 1; k <= g + 1; ++k)
                if (k >= 0 && k < (int) grid.size() && std::abs (grid[(size_t) k].index - grid[(size_t) g].index) <= 1)
                    if (auto* bands = grid[(size_t) k].tracks[(size_t) t])
                    {
                        for (int b = 0; b < kNumBands; ++b)
                            acc[(size_t) b] += dbToPower ((*bands)[(size_t) b]);
                        ++n;
                    }
            for (int b = 0; b < kNumBands; ++b)
                smoothed[(size_t) g][(size_t) t][(size_t) b] = powerToDb (acc[(size_t) b] / juce::jmax (1, n));
            smoothGrid[(size_t) g].tracks[(size_t) t] = &smoothed[(size_t) g][(size_t) t];
        }
    }

    for (int g = 0; g < (int) grid.size(); ++g)
    {
        const auto& col = smoothGrid[(size_t) g];
        float framePeak = -1000.0f;
        for (int t = 0; t < numTracks; ++t)
        {
            trackPeak[(size_t) t] = -1000.0f;
            if (auto* bands = col.tracks[(size_t) t])
                for (auto v : *bands)
                    trackPeak[(size_t) t] = std::max (trackPeak[(size_t) t], v);
            framePeak = std::max (framePeak, trackPeak[(size_t) t]);
        }
        for (int t = 0; t < numTracks; ++t)
            if (auto* bands = col.tracks[(size_t) t])
                for (int b = 0; b < kNumBands; ++b)
                {
                    const float lvl = (*bands)[(size_t) b];
                    if (lvl >= p.floorDb && lvl >= trackPeak[(size_t) t] - p.ownRangeDb && lvl >= framePeak - p.mixRangeDb)
                        presence[(size_t) g][(size_t) t] |= (1u << b);
                }
        for (int b = 0; b < kNumBands; ++b)
        {
            float loudest = -1000.0f;
            for (int t = 0; t < numTracks; ++t)
                if (auto* bands = col.tracks[(size_t) t])
                    loudest = std::max (loudest, (*bands)[(size_t) b]);
            if (loudest < p.floorDb || loudest < framePeak - p.mixRangeDb)
                continue;

            significant.clear();
            for (int t = 0; t < numTracks; ++t)
                if (auto* bands = col.tracks[(size_t) t])
                {
                    const float lvl = (*bands)[(size_t) b];
                    if (lvl >= p.floorDb && lvl >= loudest - 24.0f && lvl >= trackPeak[(size_t) t] - p.ownRangeDb)
                        significant.push_back (t);
                }

            for (size_t i = 0; i < significant.size(); ++i)
                for (size_t j = i + 1; j < significant.size(); ++j)
                {
                    const int a = significant[i], c = significant[j];
                    const float la = (*col.tracks[(size_t) a])[(size_t) b];
                    const float lc = (*col.tracks[(size_t) c])[(size_t) b];
                    const int pi = pairIndex (a, c);
                    auto& st = stats[(size_t) pi][(size_t) b];
                    ++st.bothActive;
                    if (isMaskingCell (la, lc, loudest, p))
                    {
                        const float strength = 1.0f - std::abs (la - lc) / (p.closeRangeDb * 1.25f);
                        ++st.clashCount;
                        st.strengthSum += strength;
                        st.weightedSum += strength * earWeight (b);
                        st.diffSum += la - lc;
                        cells[(size_t) pi][(size_t) b].push_back (g);
                    }
                }
        }
    }

    const double windowSeconds = (double) grid.size() * p.gridSeconds;
    const int minCount = std::max (3, (int) std::ceil (grid.size() * p.minClashFraction));

    for (int a = 0; a < numTracks; ++a)
        for (int c = a + 1; c < numTracks; ++c)
        {
            const int pi = pairIndex (a, c);
            auto& st = stats[(size_t) pi];
            int b = 0;
            while (b < kNumBands)
            {
                if (st[(size_t) b].clashCount < minCount) { ++b; continue; }
                int b2 = b;
                while (b2 + 1 < kNumBands && st[(size_t) (b2 + 1)].clashCount >= minCount)
                    ++b2;

                ClashRegion r;
                r.bandLo = b;
                r.bandHi = b2;
                double strengthSum = 0, weighted = 0, diffSum = 0;
                int clashCells = 0;
                std::vector<int> clashCols, activeCols;
                juce::uint32 regionMask = 0;
                for (int k = b; k <= b2; ++k)
                    regionMask |= (1u << k);
                for (int gi = 0; gi < (int) grid.size(); ++gi)
                    if (((presence[(size_t) gi][(size_t) a] | presence[(size_t) gi][(size_t) c]) & regionMask) != 0)
                        activeCols.push_back (gi); // either track is playing in this range
                for (int k = b; k <= b2; ++k)
                {
                    strengthSum += st[(size_t) k].strengthSum;
                    weighted += st[(size_t) k].weightedSum;
                    diffSum += st[(size_t) k].diffSum;
                    clashCells += st[(size_t) k].clashCount;
                    clashCols.insert (clashCols.end(), cells[(size_t) pi][(size_t) k].begin(), cells[(size_t) pi][(size_t) k].end());
                }
                std::sort (clashCols.begin(), clashCols.end());
                clashCols.erase (std::unique (clashCols.begin(), clashCols.end()), clashCols.end());

                r.meanStrength = (float) (strengthSum / std::max (1, clashCells));
                const float diff = (float) (diffSum / std::max (1, clashCells));
                r.clashSeconds = clashCols.size() * p.gridSeconds;
                r.bothActiveSeconds = activeCols.size() * p.gridSeconds;
                r.windowSeconds = windowSeconds;
                r.intermittent = r.bothActiveSeconds > 0 && (r.clashSeconds / r.bothActiveSeconds) < p.intermittentRatio;

                // total clash "mass": strength x ear weight summed over every clashing cell, per second of window,
                // so it falls as soon as fewer bands or frames clash (full overlap = 10 * s * w * sqrt(width))
                const int width = b2 - b + 1;
                r.score = 10.0 * weighted / (double) grid.size() / std::sqrt ((double) width);

                // A = louder track on average
                if (diff >= 0) { r.trackA = a; r.trackB = c; r.meanDiffDb = diff; }
                else { r.trackA = c; r.trackB = a; r.meanDiffDb = -diff; }

                // spans: merge clash columns closer than 0.5 s in host time
                for (int gi : clashCols)
                {
                    const double t = grid[(size_t) gi].time;
                    if (! r.spans.empty() && t >= r.spans.back().first && t - r.spans.back().second <= 0.5)
                        r.spans.back().second = t + p.gridSeconds;
                    else
                        r.spans.push_back ({ t, t + p.gridSeconds });
                }

                if (! sections.empty())
                {
                    std::map<juce::String, double> perSection;
                    std::map<juce::String, double> sectionPresent;
                    for (int gi : activeCols)
                        for (auto& s : sections)
                            if (grid[(size_t) gi].time >= s.start && grid[(size_t) gi].time < s.end)
                                sectionPresent[s.name] += p.gridSeconds;
                    for (int gi : clashCols)
                        for (auto& s : sections)
                            if (grid[(size_t) gi].time >= s.start && grid[(size_t) gi].time < s.end)
                                perSection[s.name] += p.gridSeconds;
                    for (auto& [name, secs] : perSection)
                        if (secs >= 0.5 || secs >= 0.3 * sectionPresent[name])
                            r.sections.addIfNotAlreadyThere (name);
                    juce::StringArray allNames;
                    for (auto& [name, secs] : sectionPresent)
                        allNames.addIfNotAlreadyThere (name);
                    r.inAllSections = r.sections.size() == allNames.size();
                }

                const auto& ka = keys[(size_t) juce::jmin (a, c)];
                const auto& kb = keys[(size_t) juce::jmax (a, c)];
                r.key = "clash|" + ka + "|" + kb + "|" + juce::String (bandCentres()[(size_t) b], 0) + "-"
                        + juce::String (bandCentres()[(size_t) b2], 0);
                out.push_back (std::move (r));
                b = b2 + 1;
            }
        }

    std::sort (out.begin(), out.end(), [] (const ClashRegion& x, const ClashRegion& y) { return x.score > y.score; });
    return out;
}

std::vector<BandArray> energyShares (const std::vector<GridColumn>& grid, int numTracks)
{
    std::vector<std::array<double, kNumBands>> acc ((size_t) numTracks);
    for (auto& a : acc)
        a.fill (0.0);
    for (auto& col : grid)
        for (int t = 0; t < numTracks && t < (int) col.tracks.size(); ++t)
            if (auto* bands = col.tracks[(size_t) t])
                for (int b = 0; b < kNumBands; ++b)
                    acc[(size_t) t][(size_t) b] += dbToPower ((*bands)[(size_t) b]);

    std::vector<BandArray> shares ((size_t) numTracks);
    for (int b = 0; b < kNumBands; ++b)
    {
        double total = 0;
        for (int t = 0; t < numTracks; ++t)
            total += acc[(size_t) t][(size_t) b];
        for (int t = 0; t < numTracks; ++t)
            shares[(size_t) t][(size_t) b] = total > 0 ? (float) (acc[(size_t) t][(size_t) b] / total) : 0.0f;
    }
    return shares;
}
} // namespace mm
