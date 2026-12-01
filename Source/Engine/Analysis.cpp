#include "Analysis.h"
#include "../Core/Phrases.h"
#include <algorithm>
#include <numeric>

namespace maskmap
{
    //==========================================================================
    std::vector<LaneResponse> buildResponses (const std::vector<MainEngine::Lane>& lanes, const std::vector<FixSettings>& fixes)
    {
        std::vector<LaneResponse> out (lanes.size());
        for (size_t l = 0; l < lanes.size() && l < fixes.size(); ++l)
        {
            const auto& fx = fixes[l];
            auto& r = out[l];
            if (fx.isEmpty() || lanes[l].bypassed) continue;
            r.any = true;

            FixSettings stat = fx;
            stat.numBands = 0;
            for (int i = 0; i < fx.numBands; ++i)
                if (! fx.bands[i].isDynamic()) stat.bands[stat.numBands++] = fx.bands[i];
            r.staticDb = stat.responseAtBands (0.0f, true);

            for (int i = 0; i < fx.numBands; ++i)
            {
                const auto& b = fx.bands[i];
                if (! b.isDynamic() || ! b.isActive()) continue;
                LaneResponse::Dyn d;
                for (size_t t = 0; t < lanes.size(); ++t)
                    if (lanes[t].uuid == b.getTrigger()) d.triggerLane = (int) t;
                d.triggerBand = bandForFrequency (b.triggerFreq > 0 ? b.triggerFreq : b.freq);
                d.threshold = b.thresholdDb;
                FixSettings one;
                one.numBands = 1;
                one.bands[0] = b;
                d.fullDb = one.responseAtBands (1.0f, false);
                r.dynamic.push_back (d);
            }
        }
        return out;
    }

    static float triggerLevelDb (const BandArray& pre, int band)
    {
        double p = 0;
        for (int b = std::max (0, band - 1); b <= std::min (kNumBands - 1, band + 1); ++b)
            if (pre[(size_t) b] > kMinDb + 1) p += dbToPower (pre[(size_t) b]);
        return powerToDb (p);
    }

    //==========================================================================
    RecentSource::RecentSource (const MainEngine& e, int lastN, const std::vector<LaneResponse>& r, int nl)
        : engine (e), resp (r), count (std::min (lastN, e.getRecentCount())), numLanes (nl) {}

    void RecentSource::get (int index, FrameData& out) const
    {
        const auto& ring = engine.getRecent();
        const int cap = (int) ring.size();
        const int start = (engine.getRecentPos() - count + cap * 2) % cap;
        const auto& f = ring[(size_t) ((start + index) % cap)];

        out.timeSec = f.timeSec;
        out.masterMs = f.masterMs;
        out.masterDb = f.masterDb;
        out.silent = f.silent;
        out.lane.resize ((size_t) numLanes);

        // pre-fix levels first (dynamic bands look at their trigger's pre-fix level)
        for (int l = 0; l < numLanes; ++l)
        {
            auto& dst = out.lane[(size_t) l];
            if (l < kMaxLanes && (f.laneMask >> l) & 1u)
                for (int b = 0; b < kNumBands; ++b)
                {
                    const auto q = f.pre[(size_t) l][(size_t) b];
                    dst[(size_t) b] = q <= 2 ? kMinDb : MainEngine::unquant (q);
                }
            else
                dst.fill (kMinDb);
        }

        // add each lane's fixes (dynamic bands look at their trigger's PRE-fix level)
        thread_local std::vector<BandArray> adds;
        adds.assign ((size_t) numLanes, BandArray {});
        thread_local std::vector<char> has;
        has.assign ((size_t) numLanes, 0);
        for (int l = 0; l < numLanes && l < (int) resp.size(); ++l)
        {
            const auto& r = resp[(size_t) l];
            if (! r.any) continue;
            BandArray add = r.staticDb;
            for (const auto& d : r.dynamic)
                if (d.triggerLane >= 0 && d.triggerLane < numLanes
                    && triggerLevelDb (out.lane[(size_t) d.triggerLane], d.triggerBand) > d.threshold)
                    for (int b = 0; b < kNumBands; ++b) add[(size_t) b] += d.fullDb[(size_t) b];
            adds[(size_t) l] = add;
            has[(size_t) l] = 1;
        }
        for (int l = 0; l < numLanes; ++l)
            if (has[(size_t) l])
                for (int b = 0; b < kNumBands; ++b)
                    if (out.lane[(size_t) l][(size_t) b] > kMinDb + 1)
                        out.lane[(size_t) l][(size_t) b] += adds[(size_t) l][(size_t) b];
    }

    //==========================================================================
    HistorySource::HistorySource (const MainEngine& e, std::vector<int64_t> s, int nl)
        : engine (e), slots (std::move (s)), numLanes (nl) {}

    void HistorySource::get (int index, FrameData& out) const
    {
        const auto slot = slots[(size_t) index];
        const int idx = (int) (slot % engine.histCapacity());
        out.timeSec = (float) slot * 0.1f;
        out.masterMs = engine.histMasterMs (idx);
        const auto* ml = engine.histMasterLevel (idx);
        bool any = false;
        for (int b = 0; b < kNumBands; ++b)
        {
            out.masterDb[(size_t) b] = ml[b] <= 2 ? kMinDb : MainEngine::unquant (ml[b]);
            any = any || ml[b] > 2;
        }
        out.silent = ! any;
        out.lane.resize ((size_t) numLanes);
        const auto& lanes = engine.getLanes();
        for (int l = 0; l < numLanes; ++l)
        {
            auto& dst = out.lane[(size_t) l];
            const auto& lane = lanes[(size_t) l];
            if (lane.histLevel.empty()) { dst.fill (kMinDb); continue; }
            const uint8_t* lv = lane.histLevel.data() + (size_t) idx * kNumBands;
            for (int b = 0; b < kNumBands; ++b) dst[(size_t) b] = lv[b] <= 2 ? kMinDb : MainEngine::unquant (lv[b]);
        }
    }

    //==========================================================================
    namespace
    {
        constexpr float kPresentDb = -70.0f;
        constexpr float kOwnRangeDb = 20.0f;   // a band only counts if it's a real part of the track's own sound

        struct PairAcc
        {
            std::array<float, kNumBands> strength {};
            std::array<int, kNumBands> count {};
            std::array<double, kNumBands> diffSum {};
            std::vector<std::pair<int, uint32_t>> hits;   // frame index, clash band mask
        };

        int sectionAt (const std::vector<Marker>& markers, float t)
        {
            int s = -1;
            for (int i = 0; i < (int) markers.size(); ++i)
                if (markers[(size_t) i].timeSec <= t + 0.05) s = i;
            return s;
        }
    }

    CoreResult analyseFrames (const FrameSource& src, const std::vector<MainEngine::Lane>& lanes, const std::vector<Marker>& markers, bool clashesOnly)
    {
        CoreResult r;
        const int n = (int) lanes.size();
        r.lanePow.assign ((size_t) n, {});
        r.maskMargin.assign ((size_t) n, {});
        r.topMasker.assign ((size_t) n, {});
        std::vector<std::array<int, kNumBands>> active ((size_t) n);
        std::vector<std::array<int, kNumBands>> marginCount ((size_t) n);
        std::vector<std::vector<std::array<int, kMaxLanes>>> maskerCounts ((size_t) n);
        for (int l = 0; l < n; ++l)
            if (isProtected (lanes[(size_t) l].kind)) maskerCounts[(size_t) l].assign (kNumBands, {});

        std::map<int, PairAcc> pairs;
        std::vector<float> frameTimes;
        std::vector<int> frameSection;
        std::vector<int> sectionFrames (markers.size() + 1, 0);

        LoudnessAccumulator loud;
        std::array<double, 30> stRing {};
        int stCount = 0, stPos = 0;

        FrameData f;
        std::vector<std::pair<int, float>> present;
        present.reserve ((size_t) n);

        for (int i = 0; i < src.size(); ++i)
        {
            src.get (i, f);
            stRing[(size_t) stPos] = f.masterMs; stPos = (stPos + 1) % 30; stCount = std::min (stCount + 1, 30);
            double st = 0; for (int k = 0; k < stCount; ++k) st += stRing[(size_t) k];
            st /= std::max (1, stCount);
            loud.add100ms (f.masterMs);
            if (f.silent || msToLufs (st) < -60.0f || msToLufs (f.masterMs) < -70.0f) continue;

            const int fi = (int) frameTimes.size();
            frameTimes.push_back (f.timeSec);
            const int sec = sectionAt (markers, f.timeSec);
            frameSection.push_back (sec);
            sectionFrames[(size_t) (sec + 1)]++;

            for (int b = 0; b < kNumBands; ++b) r.mixPow[(size_t) b] += f.masterDb[(size_t) b] > kMinDb + 1 ? dbToPower (f.masterDb[(size_t) b]) : 0.0;

            // each track's loudest band in this frame
            std::vector<float> ownPeak ((size_t) n, kMinDb);
            for (int l = 0; l < n; ++l)
                for (int b = 0; b < kNumBands; ++b) ownPeak[(size_t) l] = std::max (ownPeak[(size_t) l], f.lane[(size_t) l][(size_t) b]);

            for (int b = 0; b < kNumBands; ++b)
            {
                present.clear();
                float loudest = kMinDb;
                for (int l = 0; l < n; ++l)
                {
                    const float v = f.lane[(size_t) l][(size_t) b];
                    if (v > kMinDb + 1) r.lanePow[(size_t) l][(size_t) b] += dbToPower (v);
                    if (v > kPresentDb && v > ownPeak[(size_t) l] - kOwnRangeDb) { present.emplace_back (l, v); active[(size_t) l][(size_t) b]++; loudest = std::max (loudest, v); }
                }

                // masking of protected tracks
                for (auto [l, v] : present)
                {
                    if (maskerCounts[(size_t) l].empty()) continue;
                    float other = kMinDb; int who = -1;
                    for (auto [o, ov] : present) if (o != l && ov > other) { other = ov; who = o; }
                    r.maskMargin[(size_t) l][(size_t) b] += who >= 0 ? std::min (20.0f, v - other) : 20.0f;
                    marginCount[(size_t) l][(size_t) b]++;
                    if (who >= 0 && who < kMaxLanes) maskerCounts[(size_t) l][(size_t) b][(size_t) who]++;
                }

                if (present.size() < 2) continue;
                for (size_t x = 0; x < present.size(); ++x)
                {
                    if (present[x].second < loudest - 12.0f) continue;
                    for (size_t y = x + 1; y < present.size(); ++y)
                    {
                        if (present[y].second < loudest - 12.0f) continue;
                        const float d = present[x].second - present[y].second;
                        if (std::abs (d) > 6.0f) continue;
                        const int a = present[x].first, c = present[y].first;
                        auto& acc = pairs[a * kMaxLanes + c];
                        acc.strength[(size_t) b] += 1.0f - std::abs (d) / 6.0f;
                        acc.count[(size_t) b]++;
                        acc.diffSum[(size_t) b] += d;
                        if (acc.hits.empty() || acc.hits.back().first != fi) acc.hits.emplace_back (fi, 0u);
                        acc.hits.back().second |= (1u << b);
                    }
                }
            }
        }

        const int counted = (int) frameTimes.size();
        r.frames = counted;
        if (counted == 0) return r;

        // ---- tonal balance + shares ----
        for (auto& p : r.mixPow) p /= counted;
        r.mix = Curve::fromPowers (r.mixPow);
        r.lufs = loud.integratedLufs();
        r.valid = r.mix.valid;

        r.share.assign ((size_t) n, {});
        r.bandShare.assign ((size_t) n, {});
        r.avgDb.assign ((size_t) n, {});
        for (auto& lp : r.lanePow) for (auto& p : lp) p /= counted;
        for (int b = 0; b < kNumBands; ++b)
        {
            double tot = 0;
            for (int l = 0; l < n; ++l) tot += r.lanePow[(size_t) l][(size_t) b];
            for (int l = 0; l < n; ++l)
            {
                r.bandShare[(size_t) l][(size_t) b] = tot > 0 ? (float) (r.lanePow[(size_t) l][(size_t) b] / tot) : 0.0f;
                r.avgDb[(size_t) l][(size_t) b] = powerToDb (r.lanePow[(size_t) l][(size_t) b]);
            }
        }
        for (int s = 0; s < kNumSummary; ++s)
        {
            const auto [b0, b1] = summaryBandRange (s);
            double tot = 0;
            std::vector<double> per ((size_t) n, 0.0);
            for (int l = 0; l < n; ++l) { for (int b = b0; b <= b1; ++b) per[(size_t) l] += r.lanePow[(size_t) l][(size_t) b]; tot += per[(size_t) l]; }
            for (int l = 0; l < n; ++l) r.share[(size_t) l][(size_t) s] = tot > 0 ? (float) (per[(size_t) l] / tot) : 0.0f;
        }
        for (int l = 0; l < n; ++l)
            for (int b = 0; b < kNumBands; ++b)
            {
                const int c = marginCount[(size_t) l][(size_t) b];
                r.maskMargin[(size_t) l][(size_t) b] = c > 0 ? r.maskMargin[(size_t) l][(size_t) b] / c : 20.0f;
                int best = -1, bestC = 0;
                if (! maskerCounts[(size_t) l].empty())
                    for (int o = 0; o < std::min (n, kMaxLanes); ++o)
                        if (maskerCounts[(size_t) l][(size_t) b][(size_t) o] > bestC) { bestC = maskerCounts[(size_t) l][(size_t) b][(size_t) o]; best = o; }
                r.topMasker[(size_t) l][(size_t) b] = best;
            }
        juce::ignoreUnused (clashesOnly);

        // ---- clash regions ----
        for (auto& [key, acc] : pairs)
        {
            const int a = key / kMaxLanes, c = key % kMaxLanes;
            std::array<float, kNumBands> score {};
            for (int b = 0; b < kNumBands; ++b)
            {
                if (acc.count[(size_t) b] == 0) continue;
                const float meanS = acc.strength[(size_t) b] / acc.count[(size_t) b];
                const float dur = std::sqrt ((float) acc.count[(size_t) b] / (float) counted);
                score[(size_t) b] = meanS * dur * bandEarWeight (b);
            }

            int b = 0;
            while (b < kNumBands)
            {
                if (score[(size_t) b] < 0.05f) { ++b; continue; }
                int e = b;
                while (e + 1 < kNumBands && score[(size_t) e + 1] >= 0.05f && e - b < 8) ++e;

                ClashRegion reg;
                reg.firstBand = b; reg.lastBand = e;
                double diff = 0; int peakCount = 0, peakBand = b;
                for (int k = b; k <= e; ++k)
                {
                    reg.score += score[(size_t) k];
                    diff += acc.diffSum[(size_t) k];
                    if (acc.count[(size_t) k] > peakCount) { peakCount = acc.count[(size_t) k]; peakBand = k; }
                }
                b = e + 1;
                if (reg.score < kMinClash) continue;

                const int activeMax = std::max (active[(size_t) a][(size_t) peakBand], active[(size_t) c][(size_t) peakBand]);
                reg.intermittent = activeMax > 0 && (float) peakCount / (float) activeMax < 0.6f;

                // who is protected (A) and who yields (B)?
                const int ia = importance (lanes[(size_t) a].kind), ic = importance (lanes[(size_t) c].kind);
                int protect, yield;
                if (ia != ic) { protect = ia > ic ? a : c; yield = ia > ic ? c : a; }
                else          { yield = diff >= 0 ? a : c; protect = yield == a ? c : a; } // cut the louder one
                reg.laneA = protect; reg.laneB = yield;
                reg.id = lanes[(size_t) protect].uuid.substring (0, 8) + "-" + lanes[(size_t) yield].uuid.substring (0, 8) + "-" + juce::String (reg.centreBand());

                // when does it happen?
                uint32_t mask = 0;
                for (int k = reg.firstBand; k <= reg.lastBand; ++k) mask |= (1u << k);
                std::vector<int> secCount (markers.size() + 1, 0);
                float segStart = -1, segEnd = -1;
                for (auto [fi, m] : acc.hits)
                {
                    if ((m & mask) == 0) continue;
                    const float t = frameTimes[(size_t) fi];
                    secCount[(size_t) (frameSection[(size_t) fi] + 1)]++;
                    if (segStart < 0) { segStart = segEnd = t; continue; }
                    if (t - segEnd <= 1.0f && t >= segEnd) segEnd = t;
                    else { if (segEnd - segStart >= 0.2f && reg.segments.size() < 40) reg.segments.emplace_back (segStart, segEnd + 0.1f); segStart = segEnd = t; }
                }
                if (segStart >= 0 && reg.segments.size() < 40) reg.segments.emplace_back (segStart, segEnd + 0.1f);

                for (int s = 0; s < (int) markers.size(); ++s)
                {
                    const int tot = sectionFrames[(size_t) s + 1];
                    if (tot >= 5 && (float) secCount[(size_t) s + 1] / (float) tot >= 0.3f && ! reg.sections.contains (markers[(size_t) s].name))
                        reg.sections.add (markers[(size_t) s].name);
                }
                if (reg.sections.size() > 0 && reg.sections.size() * 2 > (int) markers.size() + 1 && ! reg.intermittent)
                    reg.sections.clear(); // happens nearly everywhere: don't list sections

                r.clashes.push_back (std::move (reg));
            }
        }

        std::sort (r.clashes.begin(), r.clashes.end(), [] (const ClashRegion& x, const ClashRegion& y) { return x.score > y.score; });
        if (r.clashes.size() > 40) r.clashes.resize (40);
        return r;
    }

    //==========================================================================
    namespace rules
    {
        bool lowsThin (const SummaryArray& d)   { return d[Sub] < -kBalancedDb || d[Low] < -kBalancedDb || d[LowMid] < -kBalancedDb; }
        bool isHighBand (int s)                 { return s == Presence || s == Air; }

        bool skipHighCut (int s, const SummaryArray& d)
        {
            // "Fix the cause, not the top end": a mix that looks too bright is
            // often a mix that's too thin. Fill out the lows first.
            return isHighBand (s) && d[(size_t) s] > 0 && lowsThin (d);
        }

        bool boostAllowed (int s, const SummaryArray& d)
        {
            bool anyExcess = false;
            for (int k = 0; k < kNumSummary; ++k) anyExcess = anyExcess || d[(size_t) k] > kBalancedDb;
            if (! anyExcess) return true;                                  // nothing to cut instead
            if (s >= Mid) return true;                                     // clarity: small boosts allowed
            const bool highsBright = d[HighMid] > kBalancedDb || d[Presence] > kBalancedDb || d[Air] > kBalancedDb;
            return s <= LowMid && highsBright;                             // thin lows behind a "bright" top
        }

        float minShareFor (int s, bool over) { return (over && isHighBand (s)) ? 0.25f : 0.05f; }
        float protectedWeight (bool over)     { return over ? 0.3f : 1.0f; }

        BandChoice tonalBand (int s, Instrument kind, const BandArray& bandDiff, bool over)
        {
            const auto [b0, b1] = summaryBandRange (s);
            int best = (b0 + b1) / 2; float bestV = -1e9f;
            for (int b = b0; b <= b1; ++b)
            {
                const float v = over ? bandDiff[(size_t) b] : -bandDiff[(size_t) b];
                if (v > bestV) { bestV = v; best = b; }
            }
            BandChoice c;
            c.key = "t" + juce::String (s) + (over ? "c" : "b");
            juce::ignoreUnused (kind);
            if (s == Sub)
            {
                c.type = FixType::LowShelf; c.freq = 70.0f; c.q = 0.707f;   // the whole sub region
            }
            else
            {
                c.type = FixType::Bell;
                c.freq = bandCentres()[(size_t) best];
                c.q = s >= HighMid ? 1.4f : (s == Low ? 0.7f : 0.9f);   // narrower in the top end, never a treble shelf
                if (s == Air) c.freq = std::min (c.freq, 12500.0f);
            }
            return c;
        }

        float limitLow (int s, Instrument kind)
        {
            if (isProtected (kind)) return -1.5f;
            if (isHighBand (s)) return -2.0f;
            return kMaxCutDb;
        }

        float limitHigh (Instrument kind) { return isProtected (kind) ? 1.5f : kMaxBoostDb; }

        std::vector<float> distribute (const std::vector<float>& frac, const std::vector<float>& w, float target)
        {
            std::vector<float> out (frac.size(), 0.0f);
            if (frac.empty() || std::abs (target) < 1.0e-4f) return out;
            double rest = 1.0;
            for (auto f : frac) rest -= f;
            rest = std::max (0.0, rest);
            auto mixChange = [&] (double k)
            {
                double s = rest;
                for (size_t i = 0; i < frac.size(); ++i) s += frac[i] * std::pow (10.0, k * w[i] / 10.0);
                return 10.0 * std::log10 (std::max (1.0e-9, s));
            };
            double lo = target < 0 ? -24.0 : 0.0, hi = target < 0 ? 0.0 : 12.0;
            for (int it = 0; it < 40; ++it)
            {
                const double mid = 0.5 * (lo + hi);
                if ((mixChange (mid) < target) == (target < 0)) { if (target < 0) lo = mid; else hi = mid; }
                else { if (target < 0) hi = mid; else lo = mid; }
            }
            const double k = 0.5 * (lo + hi);
            for (size_t i = 0; i < frac.size(); ++i) out[i] = (float) (k * w[i]);
            return out;
        }

        float clashImpact (const ClashRegion& c) { return c.score * 2.5f; }
        float tonalImpact (int s, float d)       { return std::max (0.0f, std::abs (d) - kBalancedDb) * summaryEarWeight (s) * 1.5f; }

        juce::String dbText (float db)
        {
            const auto mag = std::round (std::abs (db) * 2.0f) / 2.0f;
            return (db >= 0 ? "+" : juce::String (juce::CharPointer_UTF8 ("\xe2\x88\x92"))) + juce::String (mag, mag == std::floor (mag) ? 0 : 1) + " dB";
        }
    }

    //==========================================================================
    float currentExcessFor (const PlanItem& item, const CoreResult& core, const Curve* ref)
    {
        if (item.isClash)
        {
            for (const auto& c : core.clashes)
                if (c.id == item.id.fromFirstOccurrenceOf ("clash:", false, false))
                    return std::max (0.0f, c.score - kSignificantClash);
            return 0.0f;
        }
        if (ref == nullptr || ! core.valid || item.summaryBand < 0) return 0.0f;
        const float d = compareCurves (core.mix, *ref).summary[(size_t) item.summaryBand];
        return std::max (0.0f, std::abs (d) - kBalancedDb);
    }

    void buildFindings (const FindingsInput& in, std::vector<Verdict>& verdicts, std::vector<PlanItem>& plan)
    {
        verdicts.clear(); plan.clear();
        const auto& core = *in.core;
        const auto& lanes = *in.lanes;
        const bool haveTracks = in.numAlive > 0;
        const bool haveRef = in.reference != nullptr && in.reference->valid && core.valid;

        auto laneName = [&] (int l) { return lanes[(size_t) l].name.isNotEmpty() ? lanes[(size_t) l].name : juce::String ("Track ") + juce::String::charToString ((juce::juce_wchar) ('A' + l % 26)); };
        auto usable = [&] (int l) { return l >= 0 && l < (int) lanes.size() && lanes[(size_t) l].alive && ! lanes[(size_t) l].bypassed; };
        auto pct = [] (float s) { return juce::String ((int) std::round (s * 100.0f)) + "%"; };

        SummaryArray diff {};
        BandArray bandDiff {};
        if (haveRef)
        {
            const auto cmp = compareCurves (core.mix, *in.reference);
            diff = cmp.summary;
            bandDiff = cmp.band;
        }

        std::vector<int> clashVerdictProtected;

        // ---- tonal problems ----
        if (haveRef)
        {
            bool allBalanced = true;
            for (int s = 0; s < kNumSummary; ++s)
            {
                const float d = diff[(size_t) s];
                const int sev = std::abs (severityOf (d));
                if (sev == 0) continue;
                allBalanced = false;
                const bool over = d > 0;

                PlanItem item;
                item.id = "tonal:" + juce::String (s);
                item.summaryBand = s;
                item.impact = rules::tonalImpact (s, d);

                Verdict v;
                v.id = item.id;
                v.summaryBand = s;
                v.score = item.impact;
                v.text = phrases::tonal (s, over, sev);

                // culprits
                std::vector<int> order;
                for (int l = 0; l < (int) lanes.size(); ++l)
                    if (usable (l) && l < (int) core.share.size() && core.share[(size_t) l][(size_t) s] >= 0.05f) order.push_back (l);
                std::sort (order.begin(), order.end(), [&] (int x, int y) { return core.share[(size_t) x][(size_t) s] > core.share[(size_t) y][(size_t) s]; });

                if (haveTracks && ! order.empty())
                {
                    juce::StringArray named;
                    for (int l : order) if (named.size() < 3 && core.share[(size_t) l][(size_t) s] >= 0.12f) named.add (laneName (l) + " (" + pct (core.share[(size_t) l][(size_t) s]) + ")");
                    if (named.size() > 0) v.text << " " << phrases::culprits (named);
                }

                const auto rangeText = juce::String (summaryRangeText (s));
                const auto title = juce::String (summaryName (s)) + (over ? " too heavy" : " too light") + " at " + rangeText;

                if (rules::skipHighCut (s, diff))
                {
                    item.text = title + ": it's mostly because the low end is light. MaskMap will fill out the lows instead of dulling the top.";
                    v.subline = haveTracks ? "Won't cut the top end for this. Fixing the thin low end brings it back in line." : juce::String();
                    item.optional = false;
                }
                else if (! over && ! rules::boostAllowed (s, diff))
                {
                    item.text = title + ": this should even out as the heavier bands are trimmed.";
                    item.optional = true;
                    v.subline = haveTracks ? "Will even out as the heavier bands are trimmed (no boost needed)." : juce::String();
                }
                else if (haveTracks)
                {
                    std::vector<int> movers;
                    std::vector<float> frac, w;
                    for (int l : order)
                    {
                        const float sh = core.share[(size_t) l][(size_t) s];
                        if (sh < rules::minShareFor (s, over)) continue;
                        if (over && rules::isHighBand (s) && (d <= 3.0f || (isProtected (lanes[(size_t) l].kind) && sh <= 0.5f))) continue;
                        if (! over)
                        {
                            const auto [k0, k1] = summaryBandRange (s);
                            float own = kMinDb, peak = kMinDb;
                            for (int b = 0; b < kNumBands; ++b) peak = std::max (peak, core.avgDb[(size_t) l][(size_t) b]);
                            for (int b = k0; b <= k1; ++b) own = std::max (own, core.avgDb[(size_t) l][(size_t) b]);
                            if (own < peak - 20.0f) continue;   // the track barely plays here: boosting it does nothing useful
                        }
                        movers.push_back (l);
                        frac.push_back (sh);
                        w.push_back (sh * (isProtected (lanes[(size_t) l].kind) ? rules::protectedWeight (over) : 1.0f));
                    }
                    if (! w.empty())
                    {
                        const float mx = *std::max_element (w.begin(), w.end());
                        for (auto& x : w) x /= std::max (1.0e-6f, mx);
                    }
                    const float target = -(d - (over ? 1.0f : -1.0f));
                    auto changes = rules::distribute (frac, w, target);

                    juce::StringArray parts, names;
                    for (size_t i = 0; i < movers.size(); ++i)
                    {
                        const int l = movers[i];
                        const auto kind = lanes[(size_t) l].kind;
                        const float c = juce::jlimit (rules::limitLow (s, kind), rules::limitHigh (kind), changes[i]);
                        if (std::abs (c) < 0.25f) continue;
                        auto bc = rules::tonalBand (s, kind, bandDiff, over);
                        PlanMove m; m.lane = l; m.type = bc.type; m.freq = bc.freq; m.q = bc.q; m.expectedDb = c; m.key = bc.key;
                        item.moves.push_back (m);
                        parts.add (laneName (l) + " (about " + rules::dbText (c) + ")");
                        names.add (laneName (l));
                    }
                    if (item.moves.empty())
                    {
                        item.text = title + ": nothing MaskMap can safely change for this.";
                        item.optional = true;
                    }
                    else
                    {
                        const auto f = frequencyText (item.moves.front().freq);
                        item.text = title + ": gradually " + (over ? "trim " : "lift ") + phrases::joinNames (parts) + ".";
                        v.subline = juce::String ("Will gradually ") + (over ? "trim " : "lift ") + phrases::joinNames (names) + " around " + f + ".";
                    }
                }
                else
                {
                    item.text = title + ".";
                }

                if (item.impact < 0.6f) item.optional = true;
                plan.push_back (item);
                verdicts.push_back (v);
            }

            if (allBalanced)
            {
                Verdict v; v.id = "balanced"; v.text = phrases::allBalanced(); v.isGood = true; v.score = -1;
                verdicts.push_back (v);
            }
        }

        // ---- clashes ----
        for (int ci = 0; ci < (int) core.clashes.size(); ++ci)
        {
            const auto& c = core.clashes[(size_t) ci];
            if (c.laneA < 0 || c.laneB < 0) continue;
            const auto& A = lanes[(size_t) c.laneA]; const auto& B = lanes[(size_t) c.laneB];
            const auto range = bandRangeText (c.firstBand, c.lastBand);

            PlanItem item;
            item.id = "clash:" + c.id;
            item.isClash = true;
            item.clashIndex = ci;
            item.impact = rules::clashImpact (c);
            item.optional = ! c.significant();

            const float depth = -juce::jlimit (1.5f, 4.0f, 1.5f + c.score);
            const float f = bandCentres()[(size_t) c.centreBand()];
            const float q = juce::jlimit (0.5f, 3.0f, 1.4f / std::max (0.33f, (c.lastBand - c.firstBand + 1) / 3.0f));
            const bool protectedBoost = isProtected (A.kind) && f >= 1000.0f && f <= 5000.0f;
            const float yieldDepth = std::max (depth, isProtected (B.kind) ? -1.5f : kMaxCutDb);

            const auto when = c.sections.size() > 0 ? " in the " + phrases::joinNames (c.sections) : juce::String();
            juce::String subline;

            if (c.intermittent)
            {
                PlanMove m; m.lane = c.laneB; m.type = FixType::DynamicBell; m.freq = f; m.q = q; m.expectedDb = yieldDepth; m.triggerLane = c.laneA;
                m.key = "d" + juce::String (c.centreBand());
                item.moves.push_back (m);
                item.text = A.name + " and " + B.name + " clashing at " + range + when + ": gradually duck " + B.name + " when " + A.name + " plays (dynamic EQ, up to about " + rules::dbText (yieldDepth) + ").";
                subline = "Will duck " + B.name + " around " + frequencyText (f) + " only while " + A.name + " is playing.";
            }
            else
            {
                PlanMove m; m.lane = c.laneB; m.type = FixType::Bell; m.freq = f; m.q = q; m.expectedDb = yieldDepth;
                m.key = "c" + juce::String (c.centreBand());
                item.moves.push_back (m);
                if (protectedBoost)
                {
                    PlanMove p; p.lane = c.laneA; p.type = FixType::Bell; p.freq = f; p.q = 1.0f; p.expectedDb = 1.5f; p.key = "p" + juce::String (c.centreBand());
                    item.moves.push_back (p);
                    item.text = A.name + " buried at " + frequencyText (f) + ": gradually lift " + A.name + " (about +1.5 dB) and trim " + B.name + " (about " + rules::dbText (yieldDepth) + ").";
                    subline = "Will gradually trim " + B.name + " and give " + A.name + " a little room around " + frequencyText (f) + ".";
                }
                else
                {
                    item.text = A.name + " and " + B.name + " clashing at " + range + when + ": gradually trim " + B.name + " (about " + rules::dbText (yieldDepth) + ").";
                    subline = "Will gradually trim " + B.name + " around " + frequencyText (f) + ".";
                }
            }
            plan.push_back (item);

            if (c.significant())
            {
                phrases::ClashInfo info;
                info.nameA = A.name.isNotEmpty() ? A.name : juce::String ("Track A");
                info.nameB = B.name.isNotEmpty() ? B.name : juce::String ("Track B");
                info.kindA = A.kind; info.kindB = B.kind;
                info.rangeText = range;
                info.intermittent = c.intermittent;
                info.sections = c.sections;
                Verdict v;
                v.id = item.id; v.isClash = true; v.clashIndex = ci; v.score = item.impact;
                v.text = phrases::clash (info);
                v.subline = subline;
                verdicts.push_back (v);
                clashVerdictProtected.push_back (c.laneA);
            }
        }

        // ---- masking vs too quiet (protected tracks) ----
        for (int l = 0; l < (int) lanes.size() && l < (int) core.maskMargin.size(); ++l)
        {
            if (! usable (l) || ! isProtected (lanes[(size_t) l].kind)) continue;
            if (std::find (clashVerdictProtected.begin(), clashVerdictProtected.end(), l) != clashVerdictProtected.end()) continue;

            float margin = 0; int cnt = 0;
            std::map<int, int> who;
            for (int b = 17; b <= 24; ++b) // 1-5 kHz
            {
                if (core.avgDb[(size_t) l][(size_t) b] < -70.0f) continue;
                margin += core.maskMargin[(size_t) l][(size_t) b]; ++cnt;
                if (core.topMasker[(size_t) l][(size_t) b] >= 0) who[core.topMasker[(size_t) l][(size_t) b]]++;
            }
            if (cnt == 0) continue;
            margin /= cnt;
            const bool presenceLow = haveRef && (diff[HighMid] < -kBalancedDb || diff[Presence] < -kBalancedDb);

            if (margin < (presenceLow ? -3.0f : -6.0f))
            {
                std::vector<std::pair<int, int>> ws (who.begin(), who.end());
                std::sort (ws.begin(), ws.end(), [] (auto x, auto y) { return x.second > y.second; });
                juce::StringArray maskers;
                for (auto& [m, k] : ws) if (maskers.size() < 2 && m != l) maskers.add (laneName (m));
                if (maskers.isEmpty()) continue;
                Verdict v; v.id = "masked:" + lanes[(size_t) l].uuid; v.score = 2.0f + std::abs (margin) * 0.2f;
                v.text = phrases::masked (laneName (l), maskers, "1-5 kHz");
                v.subline = "Will trim " + phrases::joinNames (maskers) + " a little where they cover the " + laneName (l) + ".";
                verdicts.push_back (v);
            }
            else if (presenceLow && core.share[(size_t) l][HighMid] < 0.15f)
            {
                Verdict v; v.id = "quiet:" + lanes[(size_t) l].uuid; v.score = 1.0f;
                v.text = phrases::tooQuiet (laneName (l), "1-5 kHz");
                v.subline = "This one's a level thing: try turning it up, or use Balance volumes.";
                verdicts.push_back (v);
            }
        }

        if (in.numAlive == 0)
        {
            Verdict v; v.id = "hint"; v.isHint = true; v.text = phrases::noSendsHint(); v.score = -2;
            verdicts.push_back (v);
        }

        // ---- progress during matching ----
        if (in.startExcess != nullptr)
            for (auto& item : plan)
            {
                const float cur = currentExcessFor (item, core, in.reference);
                if (auto it = in.startExcess->find (item.id); it != in.startExcess->end() && it->second > 0.01f)
                    item.progress = juce::jlimit (0.0f, 1.0f, 1.0f - cur / it->second);
                item.done = cur <= 0.0f;
                if (item.done) item.progress = 1.0f;
            }

        // ---- order: worst first, same scoring for both lists ----
        std::stable_sort (plan.begin(), plan.end(), [] (const PlanItem& a, const PlanItem& b) { return a.impact > b.impact; });
        std::stable_sort (verdicts.begin(), verdicts.end(), [] (const Verdict& a, const Verdict& b) { return a.score > b.score; });
    }
}
