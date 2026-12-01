#include "Matcher.h"
#include "../Core/Phrases.h"

namespace maskmap
{
    namespace
    {
        float roundInterval (bool eco) { return eco ? 8.0f : 4.0f; }
        constexpr int kMaxRounds = 30;
        constexpr float kStepCap = 0.5f;

        bool usableLane (const MainEngine::Lane& l) { return l.alive && ! l.bypassed; }
    }

    Matcher::Matcher (MainEngine& e) : engine (e) {}

    bool Matcher::heardEnough() const { return engine.getHeardSeconds() >= 8.0; }

    std::vector<FixSettings> Matcher::currentFixes() const
    {
        std::vector<FixSettings> f;
        for (const auto& l : engine.getLanes()) f.push_back (l.fix);
        return f;
    }

    //==========================================================================
    Matcher::Model Matcher::buildModel() const
    {
        Model m;
        const auto& lanes = engine.getLanes();
        m.n = (int) lanes.size();
        const double w = std::max (1.0e-9, engine.profWeight);
        const auto& pre = engine.getProfilePre();
        const auto& post = engine.getProfilePost();
        const auto& master = engine.getProfileMaster();

        m.pre.assign ((size_t) m.n, {});
        std::array<double, kNumBands> postSum {};
        for (int l = 0; l < m.n && l < (int) pre.size(); ++l)
        {
            if (! lanes[(size_t) l].alive) continue; // removed tracks: their sound is gone from the mix
            for (int b = 0; b < kNumBands; ++b)
            {
                m.pre[(size_t) l][(size_t) b] = pre[(size_t) l][(size_t) b] / w;
                postSum[(size_t) b] += post[(size_t) l][(size_t) b] / w;
            }
        }
        for (int b = 0; b < kNumBands; ++b)
            m.unaccounted[(size_t) b] = std::max (0.0, master[(size_t) b] / w - postSum[(size_t) b]);
        return m;
    }

    float Matcher::dutyFor (int trig, int band, float threshold) const
    {
        const auto& ring = engine.getRecent();
        const int count = engine.getRecentCount(), cap = (int) ring.size();
        if (trig < 0 || trig >= kMaxLanes || count == 0) return 0.0f;
        int on = 0, total = 0;
        for (int i = 0; i < count; ++i)
        {
            const auto& f = ring[(size_t) ((engine.getRecentPos() - 1 - i + cap * 2) % cap)];
            if (f.silent) continue;
            ++total;
            if (! ((f.laneMask >> trig) & 1u)) continue;
            double p = 0;
            for (int b = std::max (0, band - 1); b <= std::min (kNumBands - 1, band + 1); ++b)
                if (f.pre[(size_t) trig][(size_t) b] > 2) p += dbToPower (MainEngine::unquant (f.pre[(size_t) trig][(size_t) b]));
            if (powerToDb (p) > threshold) ++on;
        }
        return total > 0 ? (float) on / (float) total : 0.0f;
    }

    float Matcher::cachedDuty (const Model& m, int trig, int band, float threshold) const
    {
        const auto key = std::make_tuple (trig, band, (int) std::lround (threshold * 4));
        if (auto it = m.dutyCache.find (key); it != m.dutyCache.end()) return it->second;
        const float d = dutyFor (trig, band, threshold);
        m.dutyCache[key] = d;
        return d;
    }

    float Matcher::triggerThreshold (int lane, int band) const
    {
        const auto& ring = engine.getRecent();
        const int count = engine.getRecentCount(), cap = (int) ring.size();
        double sum = 0; int n = 0;
        for (int i = 0; i < count; ++i)
        {
            const auto& f = ring[(size_t) ((engine.getRecentPos() - 1 - i + cap * 2) % cap)];
            if (! ((f.laneMask >> lane) & 1u)) continue;
            double p = 0;
            for (int b = std::max (0, band - 1); b <= std::min (kNumBands - 1, band + 1); ++b)
                if (f.pre[(size_t) lane][(size_t) b] > 2) p += dbToPower (MainEngine::unquant (f.pre[(size_t) lane][(size_t) b]));
            const float db = powerToDb (p);
            if (db > -70.0f) { sum += db; ++n; }
        }
        return n > 0 ? (float) (sum / n) - 6.0f : -40.0f;
    }

    std::vector<std::array<double, kNumBands>> Matcher::predictLanes (const Model& m, const std::vector<FixSettings>& fixes) const
    {
        const auto& lanes = engine.getLanes();
        std::vector<std::array<double, kNumBands>> out ((size_t) m.n);
        for (int l = 0; l < m.n; ++l)
        {
            const auto& fx = fixes[(size_t) l];
            if (fx.isEmpty() || lanes[(size_t) l].bypassed) { out[(size_t) l] = m.pre[(size_t) l]; continue; }

            FixSettings stat = fx; stat.numBands = 0;
            for (int i = 0; i < fx.numBands; ++i) if (! fx.bands[i].isDynamic()) stat.bands[stat.numBands++] = fx.bands[i];
            auto r = stat.responseAtBands (0.0f, true);

            for (int i = 0; i < fx.numBands; ++i)
            {
                const auto& b = fx.bands[i];
                if (! b.isDynamic() || ! b.isActive()) continue;
                int trig = -1;
                for (int t = 0; t < m.n; ++t) if (lanes[(size_t) t].uuid == b.getTrigger()) trig = t;
                const float duty = cachedDuty (m, trig, bandForFrequency (b.triggerFreq > 0 ? b.triggerFreq : b.freq), b.thresholdDb);
                FixSettings one; one.numBands = 1; one.bands[0] = b;
                const auto full = one.responseAtBands (1.0f, false);
                for (int k = 0; k < kNumBands; ++k)
                    r[(size_t) k] += (float) (10.0 * std::log10 (std::max (1.0e-9, 1.0 - duty + duty * dbToPower (full[(size_t) k]))));
            }
            for (int k = 0; k < kNumBands; ++k)
                out[(size_t) l][(size_t) k] = m.pre[(size_t) l][(size_t) k] * dbToPower (r[(size_t) k]);
        }
        return out;
    }

    std::array<double, kNumBands> Matcher::predictMix (const Model& m, const std::vector<FixSettings>& fixes) const
    {
        auto lanesP = predictLanes (m, fixes);
        std::array<double, kNumBands> mix = m.unaccounted;
        for (const auto& lp : lanesP)
            for (int b = 0; b < kNumBands; ++b) mix[(size_t) b] += lp[(size_t) b];
        return mix;
    }

    SummaryArray Matcher::diffFor (const std::array<double, kNumBands>& mix) const
    {
        SummaryArray d {};
        Curve ref;
        if (! engine.getReferenceCurve (ref)) return d;
        return compareCurves (Curve::fromPowers (mix), ref).summary;
    }

    float Matcher::brightnessDb (const std::array<double, kNumBands>& mix) const
    {
        double hi = 0, tot = 0;
        for (int b = 0; b < kNumBands; ++b) { tot += mix[(size_t) b]; if (b >= 23) hi += mix[(size_t) b]; }
        return tot > 0 ? powerToDb (hi / tot) : kMinDb;
    }

    float Matcher::clarityDb (const Model& m, const std::vector<FixSettings>& fx, int lane) const
    {
        const auto lp = predictLanes (m, fx);
        double own = 0, others = 0;
        for (int b = 17; b <= 24; ++b)
            for (int l = 0; l < m.n; ++l)
                (l == lane ? own : others) += lp[(size_t) l][(size_t) b];
        return powerToDb (own) - powerToDb (others + 1.0e-12);
    }

    std::vector<ClashRegion> Matcher::detectClashes (const std::vector<FixSettings>& fx) const
    {
        const auto& lanes = engine.getLanes();
        const auto resp = buildResponses (lanes, fx);
        RecentSource src (engine, engine.getRecentCount(), resp, (int) lanes.size());
        return analyseFrames (src, lanes, engine.getMarkers(), true).clashes;
    }

    float Matcher::closeness (const SummaryArray* diff, const std::vector<ClashRegion>& clashes, bool includeTonal, bool includeClashes)
    {
        float tonal = 100.0f, clash = 100.0f;
        if (diff != nullptr)
        {
            float ex = 0;
            for (auto d : *diff) ex += std::max (0.0f, std::abs (d) - kBalancedDb);
            tonal = 100.0f / (1.0f + (ex / kNumSummary) / 2.0f);   // never flat-lines, however far off
        }
        float cex = 0;
        for (const auto& c : clashes) cex += std::max (0.0f, c.score - kSignificantClash);
        clash = 100.0f / (1.0f + cex);

        if (includeTonal && diff != nullptr && includeClashes) return 0.7f * tonal + 0.3f * clash;
        if (includeTonal && diff != nullptr) return tonal;
        return clash;
    }

    //==========================================================================
    void Matcher::start (MatchKind k)
    {
        if (running) return;
        if (k != lastKind || finished) { history.clear(); }
        running = true; paused = false; finished = false;
        kind = k; lastKind = k;
        round = 0; noImprove = 0; totalChanges = 0;
        sinceRound = roundInterval (engine.isEco()); // first round straight away
        scoreHistory.clear();
        startExcess.clear();
        log.clear();
        stopMessage.clear(); summary.clear();
        runStart = currentFixes();
        hasStartDiff = false;
        log.insert (0, k == MatchKind::eq ? "Started matching. Small EQ changes every few seconds while the song plays."
                                          : "Started balancing volumes. Small level changes every few seconds while the song plays.");
    }

    void Matcher::stop (const juce::String& message) { if (running) finish (message); }

    void Matcher::finish (const juce::String& message)
    {
        running = false; finished = true;
        stopMessage = message;
        summary = buildSummary();
        ++summaryCounter;
        log.insert (0, message);
    }

    void Matcher::onFrame (double seconds)
    {
        paused = false;
        if (! running) return;
        sinceRound += seconds;
        if (sinceRound >= roundInterval (engine.isEco()))
        {
            sinceRound = 0;
            doRound();
        }
    }

    void Matcher::runRoundNow() { if (running) doRound(); }

    //==========================================================================
    bool Matcher::applyChange (FixSettings& fx, const Change& c, const std::vector<MainEngine::Lane>& lanes)
    {
        int idx = fx.findBand (c.key);
        if (idx < 0)
        {
            // reuse an existing band of the same kind close by (adjust, don't add)
            for (int i = 0; i < fx.numBands && idx < 0; ++i)
            {
                const auto& b = fx.bands[i];
                if (b.getType() != c.type) continue;
                if (c.type == FixType::DynamicBell && c.triggerLane >= 0 && b.getTrigger() != lanes[(size_t) c.triggerLane].uuid) continue;
                if (c.type == FixType::LowShelf || std::abs (std::log2 (b.freq / c.freq)) < 0.34f) idx = i;
            }
        }
        if (idx < 0 && fx.numBands < kMaxFixBands)
        {
            idx = fx.numBands++;
            auto& b = fx.bands[idx];
            b = FixBand();
            b.type = (int32_t) c.type; b.freq = c.freq; b.q = c.q; b.gainDb = 0.0f;
            b.setKey (c.key);
            if (c.type == FixType::DynamicBell && c.triggerLane >= 0)
            {
                b.setTrigger (lanes[(size_t) c.triggerLane].uuid);
                b.triggerFreq = c.triggerFreq;
                b.thresholdDb = c.threshold;
            }
        }
        if (idx < 0)
        {
            // all 8 bands used: fold into the nearest band of the same type
            float bestD = 1e9f;
            for (int i = 0; i < fx.numBands; ++i)
                if (fx.bands[i].getType() == c.type)
                {
                    const float d = std::abs (std::log2 (fx.bands[i].freq / c.freq));
                    if (d < bestD) { bestD = d; idx = i; }
                }
            if (idx < 0) return false;
        }
        auto& b = fx.bands[idx];
        const float before = b.gainDb;
        b.gainDb = juce::jlimit (c.lo, c.hi, b.gainDb + c.delta);
        if (std::abs (b.gainDb) < 0.01f) b.gainDb = 0.0f;
        return std::abs (b.gainDb - before) > 1.0e-4f;
    }

    std::vector<Matcher::Change> Matcher::eqChanges (const Model& m, const std::vector<FixSettings>& cur, const SummaryArray& diff, bool haveRef, const std::vector<ClashRegion>& clashes)
    {
        std::vector<Change> out;
        const auto& lanes = engine.getLanes();
        const auto lp = predictLanes (m, cur);
        std::array<double, kNumBands> mix = m.unaccounted;
        for (const auto& p : lp) for (int b = 0; b < kNumBands; ++b) mix[(size_t) b] += p[(size_t) b];

        if (haveRef)
        {
            Curve ref; engine.getReferenceCurve (ref);
            const auto bandDiff = compareCurves (Curve::fromPowers (mix), ref).band;

            for (int s = 0; s < kNumSummary; ++s)
            {
                const float d = diff[(size_t) s];
                if (std::abs (d) <= kBalancedDb) continue;
                // "optional" = small from the start; the tail of a big problem is still worked on
                const float startD = hasStartDiff ? startDiff[(size_t) s] : d;
                if (! engine.getIncludeOptional() && rules::tonalImpact (s, std::abs (startD) > std::abs (d) ? startD : d) < 0.6f) continue;
                const bool over = d > 0;
                if (rules::skipHighCut (s, diff)) continue;
                if (! over && ! rules::boostAllowed (s, diff)) continue;
                if (over && rules::isHighBand (s) && d <= 3.0f) continue;

                const auto [b0, b1] = summaryBandRange (s);
                double mixS = 0, tracksS = 0;
                for (int b = b0; b <= b1; ++b) mixS += mix[(size_t) b];
                std::vector<double> laneS ((size_t) m.n, 0.0);
                for (int l = 0; l < m.n; ++l) { for (int b = b0; b <= b1; ++b) laneS[(size_t) l] += lp[(size_t) l][(size_t) b]; tracksS += laneS[(size_t) l]; }
                if (mixS <= 0 || tracksS <= 0) continue;

                std::vector<int> movers; std::vector<float> frac, w;
                for (int l = 0; l < m.n; ++l)
                {
                    if (! usableLane (lanes[(size_t) l])) continue;
                    const float share = (float) (laneS[(size_t) l] / tracksS);
                    if (share < rules::minShareFor (s, over)) continue;
                    if (! over)
                    {
                        double peak = 0;
                        for (int k = 0; k < kNumSummary; ++k)
                        {
                            const auto [k0, k1] = summaryBandRange (k);
                            double p = 0; for (int b = k0; b <= k1; ++b) p += lp[(size_t) l][(size_t) b];
                            peak = std::max (peak, p);
                        }
                        if (laneS[(size_t) l] < peak * 0.01) continue;   // < -20 dB of its own sound: a boost does nothing useful
                    }
                    const bool prot = isProtected (lanes[(size_t) l].kind);
                    if (over && rules::isHighBand (s) && prot && share <= 0.5f) continue;
                    movers.push_back (l);
                    frac.push_back ((float) (laneS[(size_t) l] / mixS));
                    w.push_back (share * (prot ? rules::protectedWeight (over) : 1.0f));
                }
                if (movers.empty()) continue;
                const float mx = *std::max_element (w.begin(), w.end());
                for (auto& x : w) x /= std::max (1.0e-6f, mx);

                const float remaining = d - (over ? 1.0f : -1.0f);
                const float stepMag = std::max (std::abs (remaining) * 0.25f, std::min (std::abs (remaining), 0.3f));
                const auto per = rules::distribute (frac, w, over ? -stepMag : stepMag);

                for (size_t i = 0; i < movers.size(); ++i)
                {
                    const float c = juce::jlimit (-kStepCap, kStepCap, per[i]);
                    if (std::abs (c) < 0.05f) continue;
                    const int l = movers[i];
                    auto bc = rules::tonalBand (s, lanes[(size_t) l].kind, bandDiff, over);
                    Change ch;
                    ch.lane = l; ch.key = bc.key; ch.type = bc.type; ch.freq = bc.freq; ch.q = bc.q; ch.delta = c;
                    ch.lo = over ? rules::limitLow (s, lanes[(size_t) l].kind) : 0.0f;
                    ch.hi = over ? 0.0f : rules::limitHigh (lanes[(size_t) l].kind);

                    // first band for this region already at its limit? add a second one
                    // where the region is still furthest off (adjust, never stack on top)
                    const auto& fx = cur[(size_t) l];
                    const int first = fx.findBand (bc.key);
                    if (first >= 0 && (over ? fx.bands[first].gainDb <= ch.lo + 0.05f : fx.bands[first].gainDb >= ch.hi - 0.05f))
                    {
                        const auto [r0, r1] = summaryBandRange (s);
                        int best = -1; float bestV = 0.0f;
                        for (int b = r0; b <= r1; ++b)
                        {
                            if (std::abs (std::log2 (bandCentres()[(size_t) b] / fx.bands[first].freq)) < 0.67f) continue;
                            const float v = over ? bandDiff[(size_t) b] : -bandDiff[(size_t) b];
                            if (v > bestV) { bestV = v; best = b; }
                        }
                        if (best < 0 || bestV < kBalancedDb) continue;
                        ch.key = bc.key + "2";
                        ch.type = FixType::Bell;
                        ch.freq = bandCentres()[(size_t) best];
                        ch.q = 1.0f;
                    }
                    out.push_back (ch);
                }
            }
        }

        for (const auto& c : clashes)
        {
            if (! c.significant() && ! (engine.getIncludeOptional() && c.score >= kMinClash)) continue;
            if (c.laneA < 0 || c.laneB < 0 || ! usableLane (lanes[(size_t) c.laneB])) continue;
            const int centre = c.centreBand();
            const float f = bandCentres()[(size_t) centre];
            const float q = juce::jlimit (0.5f, 3.0f, 1.4f / std::max (0.33f, (c.lastBand - c.firstBand + 1) / 3.0f));
            const auto yieldKind = lanes[(size_t) c.laneB].kind;
            if (haveRef && diff[(size_t) summaryOfBand (centre)] < -1.0f && ! c.intermittent) continue;   // don't dig a dip deeper

            Change ch;
            ch.lane = c.laneB; ch.freq = f; ch.q = q; ch.delta = -kStepCap;
            ch.lo = isProtected (yieldKind) ? -1.5f : kMaxCutDb; ch.hi = 0.0f;
            if (c.intermittent && usableLane (lanes[(size_t) c.laneA]))
            {
                ch.type = FixType::DynamicBell; ch.key = "d" + juce::String (centre);
                ch.triggerLane = c.laneA; ch.triggerFreq = f; ch.threshold = triggerThreshold (c.laneA, centre);
            }
            else
            {
                ch.type = FixType::Bell; ch.key = "c" + juce::String (centre);
            }
            out.push_back (ch);

            if (! c.intermittent && isProtected (lanes[(size_t) c.laneA].kind) && f >= 1000.0f && f <= 5000.0f && usableLane (lanes[(size_t) c.laneA]))
            {
                Change p;
                p.lane = c.laneA; p.key = "p" + juce::String (centre); p.type = FixType::Bell; p.freq = f; p.q = 1.0f;
                p.delta = 0.25f; p.lo = 0.0f; p.hi = 1.5f;
                out.push_back (p);
            }
        }
        return out;
    }

    void Matcher::addMakeup (const Model& m, std::vector<FixSettings>& next, const std::vector<FixSettings>& prev, const std::vector<int>& changed, const SummaryArray& diff, bool haveRef)
    {
        // Keep each track's level: top it back up (max +1.5 dB) after EQ cuts...
        const auto lp = predictLanes (m, prev);
        for (int l : changed)
        {
            // ...but never for a track that IS the problem: if it makes up a big
            // part of a band that's too loud, topping it up would undo the cut.
            if (haveRef)
            {
                bool culprit = false;
                for (int s = 0; s < kNumSummary && ! culprit; ++s)
                {
                    if (diff[(size_t) s] <= kBalancedDb) continue;
                    const auto [b0, b1] = summaryBandRange (s);
                    double own = 0, tot = 0;
                    for (int b = b0; b <= b1; ++b)
                        for (int k = 0; k < m.n; ++k) { tot += lp[(size_t) k][(size_t) b]; if (k == l) own += lp[(size_t) k][(size_t) b]; }
                    culprit = tot > 0 && own / tot >= 0.25;
                }
                if (culprit) { next[(size_t) l].makeupDb = std::min (next[(size_t) l].makeupDb, prev[(size_t) l].makeupDb); continue; }
            }
            auto eqOnly = next[(size_t) l]; eqOnly.volumeDb = 0; eqOnly.makeupDb = 0;
            const auto r = eqOnly.responseAtBands (0.5f, false);
            double before = 0, after = 0;
            for (int b = 0; b < kNumBands; ++b)
            {
                const double p = m.pre[(size_t) l][(size_t) b] * bandKWeightPower (b);
                before += p; after += p * dbToPower (r[(size_t) b]);
            }
            if (before <= 0) continue;
            const float loss = powerToDb (after) - powerToDb (before);
            const float target = juce::jlimit (0.0f, 1.5f, -loss);
            const float cur = prev[(size_t) l].makeupDb;
            next[(size_t) l].makeupDb = cur + juce::jlimit (-0.25f, 0.25f, target - cur);
        }
    }

    void Matcher::capPerRound (std::vector<FixSettings>& next, const std::vector<FixSettings>& prev)
    {
        // No band of any track may move more than 0.5 dB in one round,
        // even where two EQ bands overlap.
        for (size_t l = 0; l < next.size(); ++l)
        {
            if (next[l] == prev[l]) continue;
            for (int attempt = 0; attempt < 4; ++attempt)
            {
                const auto a = prev[l].responseAtBands (1.0f, true), b = next[l].responseAtBands (1.0f, true);
                float worst = 0;
                for (int k = 0; k < kNumBands; ++k) worst = std::max (worst, std::abs (b[(size_t) k] - a[(size_t) k]));
                if (worst <= kStepCap + 0.01f) break;
                const float scale = kStepCap / worst * 0.98f;
                auto& n = next[l];
                n.makeupDb = prev[l].makeupDb + (n.makeupDb - prev[l].makeupDb) * scale;
                n.volumeDb = prev[l].volumeDb + (n.volumeDb - prev[l].volumeDb) * scale;
                for (int i = 0; i < n.numBands; ++i)
                {
                    const int pi = prev[l].findBand (n.bands[i].getKey());
                    const float old = pi >= 0 ? prev[l].bands[pi].gainDb : 0.0f;
                    n.bands[i].gainDb = old + (n.bands[i].gainDb - old) * scale;
                }
            }
        }
    }

    bool Matcher::volumeStep (const Model& m, std::vector<FixSettings>& fixes, const SummaryArray&)
    {
        const auto& lanes = engine.getLanes();
        const auto lp = predictLanes (m, fixes);
        double totalK = 0;
        std::vector<double> laneK ((size_t) m.n, 0.0);
        for (int l = 0; l < m.n; ++l)
        {
            for (int b = 0; b < kNumBands; ++b) laneK[(size_t) l] += lp[(size_t) l][(size_t) b] * bandKWeightPower (b);
            totalK += laneK[(size_t) l];
        }
        std::vector<int> vars;
        for (int l = 0; l < m.n; ++l)
            if (usableLane (lanes[(size_t) l]) && totalK > 0 && laneK[(size_t) l] / totalK >= 0.005) vars.push_back (l);
        if (vars.empty()) return false;

        auto J = [&] (const std::vector<FixSettings>& f)
        {
            const auto mix = predictMix (m, f);
            const auto d = diffFor (mix);
            double j = 0;
            for (int s = 0; s < kNumSummary; ++s)
            {
                const double h = std::max (0.0, (double) std::abs (d[(size_t) s]) - 1.0);
                j += summaryEarWeight (s) * h * h;
            }
            if (! harshStart)
            {
                const double pen = std::max (0.0, (double) (startBrightness - 2.0f - brightnessDb (mix)));
                j += 10.0 * pen * pen;
            }
            return j;
        };

        const double j0 = J (fixes);
        std::vector<double> grad (vars.size(), 0.0);
        double gmax = 0;
        for (size_t i = 0; i < vars.size(); ++i)
        {
            auto up = fixes, dn = fixes;
            up[(size_t) vars[i]].volumeDb += 0.25f;
            dn[(size_t) vars[i]].volumeDb -= 0.25f;
            grad[i] = (J (up) - J (dn)) / 0.5;
            gmax = std::max (gmax, std::abs (grad[i]));
        }
        if (gmax < 1.0e-6) return false;

        std::vector<double> step (vars.size());
        double wsum = 0, mean = 0;
        for (size_t i = 0; i < vars.size(); ++i)
        {
            step[i] = -grad[i] / gmax * kStepCap;
            const double ws = laneK[(size_t) vars[i]] / totalK;
            mean += ws * step[i]; wsum += ws;
        }
        if (wsum > 0) mean /= wsum;
        for (auto& s : step) s -= mean;     // rebalance, don't just turn everything up or down

        for (double t : { 1.0, 0.5, 0.25 })
        {
            auto trial = fixes;
            for (size_t i = 0; i < vars.size(); ++i)
            {
                const int l = vars[i];
                const auto laneKind = lanes[(size_t) l].kind;
                const float lo = isProtected (laneKind) ? -1.5f : kMaxCutDb, hi = isProtected (laneKind) ? 1.5f : kMaxBoostDb;
                const float d = juce::jlimit (-kStepCap, kStepCap, (float) (step[i] * t));
                trial[(size_t) l].volumeDb = juce::jlimit (lo, hi, fixes[(size_t) l].volumeDb + d);
                if (std::abs (trial[(size_t) l].volumeDb) < 0.01f) trial[(size_t) l].volumeDb = 0;
            }
            if (J (trial) < j0 - 1.0e-4)
            {
                fixes = trial;
                return true;
            }
        }
        return false;
    }

    //==========================================================================
    int Matcher::reliefStep (const Model& m, std::vector<FixSettings>& next, const std::vector<FixSettings>& cur, const SummaryArray& diff)
    {
        const auto& lanes = engine.getLanes();
        const auto lp = predictLanes (m, cur);
        int changes = 0;
        for (int s = 0; s < kNumSummary; ++s)
        {
            if (diff[(size_t) s] <= kBalancedDb || rules::isHighBand (s)) continue;
            const auto [b0, b1] = summaryBandRange (s);
            double tot = 0;
            std::vector<double> laneS ((size_t) m.n, 0.0);
            for (int l = 0; l < m.n; ++l) { for (int b = b0; b <= b1; ++b) laneS[(size_t) l] += lp[(size_t) l][(size_t) b]; tot += laneS[(size_t) l]; }
            if (tot <= 0) continue;

            // are all real contributors' cuts for this band already at their limit?
            bool exhausted = true;
            const auto key = juce::String ("t") + juce::String (s) + "c";
            for (int l = 0; l < m.n; ++l)
            {
                if (! usableLane (lanes[(size_t) l]) || laneS[(size_t) l] / tot < 0.05) continue;
                const float lim = rules::limitLow (s, lanes[(size_t) l].kind);
                const auto& fx = cur[(size_t) l];
                const int a = fx.findBand (key), b2 = fx.findBand (key + "2");
                const bool firstDone = a >= 0 && fx.bands[a].gainDb <= lim + 0.05f;
                const bool secondDone = b2 >= 0 ? fx.bands[b2].gainDb <= lim + 0.05f : fx.numBands >= kMaxFixBands;
                if (! (firstDone && secondDone)) exhausted = false;
            }
            if (! exhausted) continue;

            for (int l = 0; l < m.n; ++l)
            {
                if (! usableLane (lanes[(size_t) l]) || laneS[(size_t) l] / tot >= 0.05) continue;
                auto& fx = next[(size_t) l];
                const float before = fx.makeupDb;
                fx.makeupDb = std::min (1.5f, fx.makeupDb + 0.25f);
                if (fx.makeupDb > before + 0.01f) ++changes;
            }
            if (changes > 0) log.insert (0, juce::String (summaryName (s)) + " cuts are at MaskMap's limit, so the other tracks were nudged up a little instead.");
            break;
        }
        return changes;
    }

    void Matcher::commit (const std::vector<FixSettings>& next, int numChanges, const juce::String& line)
    {
        auto& lanes = engine.getLanesMutable();
        history.push_back (currentFixes());
        while (history.size() > (size_t) kMaxRounds) history.pop_front();

        changedLastRound.clear();
        for (size_t l = 0; l < lanes.size() && l < next.size(); ++l)
            if (lanes[l].fix != next[l]) { lanes[l].fix = next[l]; changedLastRound.push_back ((int) l); }

        engine.writeFixesToSends();
        totalChanges += numChanges;
        ++round;
        log.insert (0, line);
        while (log.size() > 60) log.remove (log.size() - 1);
    }

    void Matcher::doRound()
    {
        const auto& lanes = engine.getLanes();
        Curve ref;
        const bool haveRef = engine.getReferenceCurve (ref);
        if (kind == MatchKind::volume && ! haveRef) { finish ("Stopped. Load a reference track first."); return; }

        const auto cur = currentFixes();
        const auto m = buildModel();
        const auto mix = predictMix (m, cur);
        const auto diff = diffFor (mix);
        const auto clashes = kind == MatchKind::eq ? detectClashes (cur) : std::vector<ClashRegion>();

        const float score = closeness (haveRef ? &diff : nullptr, clashes, true, kind == MatchKind::eq);
        scoreNow = score;
        scoreHistory.push_back (score);
        nowDiff = diff;

        if (round == 0 && ! hasStartDiff)
        {
            scoreStart = bestScore = score;
            startDiff = diff; hasStartDiff = haveRef;
            startBrightness = brightnessDb (mix);
            harshStart = haveRef && (diff[Presence] > 3.0f || diff[Air] > 3.0f);
            beforeCurve = Curve::fromPowers (mix); hasBefore = true;
            startExcess.clear();
            if (haveRef)
                for (int s = 0; s < kNumSummary; ++s)
                    startExcess["tonal:" + juce::String (s)] = std::max (0.0f, std::abs (diff[(size_t) s]) - kBalancedDb);
            for (const auto& c : clashes) startExcess["clash:" + c.id] = std::max (0.0f, c.score - kSignificantClash);
        }

        int bandsOk = 0;
        for (auto d : diff) if (std::abs (d) <= kBalancedDb) ++bandsOk;
        bool clashesOk = true;
        for (const auto& c : clashes) if (c.significant()) clashesOk = false;

        // ---- stop conditions ----
        if (kind == MatchKind::eq && (haveRef ? bandsOk == kNumSummary : true) && clashesOk)
        {
            finish (haveRef ? "Done. Your mix matches the reference in 7 of 7 bands, with no big clashes left."
                            : "Done. No significant clashes left.");
            return;
        }
        if (kind == MatchKind::volume && bandsOk == kNumSummary)
        {
            finish ("Done. With these volumes your mix matches the reference in 7 of 7 bands.");
            return;
        }
        if (round > 0)
        {
            if (score > bestScore + 0.2f) { bestScore = score; noImprove = 0; }
            else if (++noImprove >= 3)
            {
                finish (kind == MatchKind::volume
                        ? "Volumes are balanced as well as they can be. " + remainingProblemText (m, cur, true)
                        : "Stopped. The rest needs a bigger change than MaskMap will make on its own. " + remainingProblemText (m, cur, false));
                return;
            }
        }
        if (round >= kMaxRounds)
        {
            finish ("Stopped after 30 rounds at " + juce::String ((int) std::round (score)) + "%. " + remainingProblemText (m, cur, kind == MatchKind::volume)
                    + " Press the button again to keep going.");
            return;
        }

        // ---- make the next small step ----
        auto next = cur;
        int numChanges = 0;
        juce::String line;

        if (kind == MatchKind::volume)
        {
            if (! volumeStep (m, next, diff))
            {
                finish ("Volumes are balanced as well as they can be. " + remainingProblemText (m, cur, true));
                return;
            }
            juce::StringArray moved;
            for (size_t l = 0; l < next.size(); ++l)
            {
                const float d = next[l].volumeDb - cur[l].volumeDb;
                if (std::abs (d) >= 0.05f) { ++numChanges; if (moved.size() < 4) moved.add (lanes[l].name + " " + rules::dbText (d)); }
            }
            line = "Round " + juce::String (round + 1) + ": " + phrases::joinNames (moved) + (numChanges > moved.size() ? " and more" : "") + ".";
        }
        else
        {
            auto changes = eqChanges (m, cur, diff, haveRef, clashes);

            // Never cut and boost the same track around the same frequency in one round.
            changes.erase (std::remove_if (changes.begin(), changes.end(), [&changes] (const Change& c)
            {
                if (c.delta <= 0) return false;
                for (const auto& o : changes)
                    if (o.lane == c.lane && o.delta < 0 && std::abs (std::log2 (o.freq / c.freq)) < 0.5f) return true;
                return false;
            }), changes.end());

            auto build = [&] (const std::vector<Change>& ch, std::vector<int>& changedLanes)
            {
                auto n = cur;
                changedLanes.clear();
                int count = 0;
                for (const auto& c : ch)
                    if (applyChange (n[(size_t) c.lane], c, lanes))
                    {
                        ++count;
                        if (std::find (changedLanes.begin(), changedLanes.end(), c.lane) == changedLanes.end()) changedLanes.push_back (c.lane);
                    }
                addMakeup (m, n, cur, changedLanes, diff, haveRef);
                capPerRound (n, cur);
                numChanges = count;
                return n;
            };

            std::vector<int> changedLanes;
            next = build (changes, changedLanes);

            // ---- no-muffling check: never dull the mix to match ----
            if (! harshStart)
            {
                const float bNow = brightnessDb (mix), bNext = brightnessDb (predictMix (m, next));
                if (bNext < startBrightness - 2.0f || bNext < bNow - 0.5f)
                {
                    changes.erase (std::remove_if (changes.begin(), changes.end(), [] (const Change& c) { return c.delta < 0 && c.freq >= 4000.0f; }), changes.end());
                    next = build (changes, changedLanes);
                    if (brightnessDb (predictMix (m, next)) < startBrightness - 2.0f)
                    {
                        for (auto& c : changes) c.delta *= 0.5f;
                        next = build (changes, changedLanes);
                    }
                    log.insert (0, "Skipped a top-end cut that would have dulled the mix.");
                }
            }

            // ---- vocal / lead clarity check ----
            for (int l = 0; l < (int) lanes.size(); ++l)
            {
                if (! usableLane (lanes[(size_t) l]) || ! isProtected (lanes[(size_t) l].kind)) continue;
                if (clarityDb (m, next, l) < clarityDb (m, cur, l) - 0.3f)
                {
                    changes.erase (std::remove_if (changes.begin(), changes.end(), [l] (const Change& c)
                    {
                        const bool inRange = c.freq >= 1000.0f && c.freq <= 5000.0f;
                        return inRange && ((c.lane == l && c.delta < 0) || (c.lane != l && c.delta > 0));
                    }), changes.end());
                    next = build (changes, changedLanes);
                    log.insert (0, "Skipped a change that would have buried the " + lanes[(size_t) l].name + ".");
                }
            }

            // Cuts on a band at their limit? Rebalance by topping up the tracks
            // that don't play there (within the +3 dB boost limit, max +1.5).
            if (haveRef) numChanges += reliefStep (m, next, cur, diff);

            if (numChanges == 0 || next == cur)
            {
                finish ("Stopped. The remaining fixes would go past MaskMap's safe limits (-6 dB cut / +3 dB boost). " + remainingProblemText (m, cur, false));
                return;
            }

            // describe the round
            juce::StringArray parts;
            std::map<juce::String, juce::StringArray> byWhat;
            for (const auto& c : changes)
            {
                const auto what = (c.type == FixType::DynamicBell ? "ducked " : (c.delta < 0 ? "trimmed " : "lifted ")) + juce::String();
                const auto key = what + "|" + frequencyText (c.freq);
                if (! byWhat[key].contains (lanes[(size_t) c.lane].name)) byWhat[key].add (lanes[(size_t) c.lane].name);
            }
            for (auto& [k, names] : byWhat)
                if (parts.size() < 3) parts.add (k.upToFirstOccurrenceOf ("|", false, false) + phrases::joinNames (names) + " at " + k.fromFirstOccurrenceOf ("|", false, false));
            line = "Round " + juce::String (round + 1) + ": " + parts.joinIntoString ("; ") + ".";
            if (haveRef)
            {
                int worst = 0;
                for (int s = 1; s < kNumSummary; ++s) if (std::abs (diff[(size_t) s]) > std::abs (diff[(size_t) worst])) worst = s;
                const auto after = diffFor (predictMix (m, next));
                line << " " << summaryName (worst) << " now " << rules::dbText (after[(size_t) worst]) << " (was " << rules::dbText (diff[(size_t) worst]) << ").";
            }
        }

        commit (next, numChanges, line);
    }

    //==========================================================================
    juce::String Matcher::remainingProblemText (const Model& m, const std::vector<FixSettings>& fx, bool forVolume) const
    {
        Curve ref;
        if (! engine.getReferenceCurve (ref)) return {};
        const auto& lanes = engine.getLanes();
        const auto lp = predictLanes (m, fx);
        const auto d = diffFor (predictMix (m, fx));
        int worst = -1; float worstEx = 0;
        for (int s = 0; s < kNumSummary; ++s)
        {
            const float ex = std::abs (d[(size_t) s]) - kBalancedDb;
            if (ex > worstEx) { worstEx = ex; worst = s; }
        }
        if (worst < 0)
        {
            if (forVolume) return {};
            for (const auto& c : detectClashes (fx))
                if (c.significant() && c.laneA >= 0 && c.laneB >= 0)
                    return "Tonally it matches, but the " + lanes[(size_t) c.laneA].name + " and " + lanes[(size_t) c.laneB].name
                           + " still overlap around " + bandRangeText (c.firstBand, c.lastBand) + ". A bigger EQ move or an arrangement change would fix that.";
            return {};
        }

        const auto [b0, b1] = summaryBandRange (worst);
        int top = -1; double topP = 0;
        for (int l = 0; l < m.n; ++l)
        {
            double p = 0;
            for (int b = b0; b <= b1; ++b) p += lp[(size_t) l][(size_t) b];
            if (lanes[(size_t) l].alive && p > topP) { topP = p; top = l; }
        }
        const bool over = d[(size_t) worst] > 0;
        const auto where = juce::String (summaryRangeText (worst));
        const auto who = top >= 0 ? lanes[(size_t) top].name : juce::String ("the mix");
        const juce::String problem = over ? (worst == LowMid ? "mud" : (worst <= Low ? "low-end weight" : "edge")) : "missing energy";

        if (forVolume)
            return "The remaining " + problem + " around " + where + " is inside the " + who + " itself, so it needs EQ. Try Apply recommended fixes.";
        return "The " + who + " is still a bit " + (over ? "heavy" : "light") + " around " + where + ".";
    }

    juce::String Matcher::buildSummary() const
    {
        const auto& lanes = engine.getLanes();
        struct Big { float amount; juce::String text; };
        std::vector<Big> bigs;
        int tracksTouched = 0;

        for (size_t l = 0; l < lanes.size(); ++l)
        {
            const auto& now = lanes[l].fix;
            const FixSettings before = l < runStart.size() ? runStart[l] : FixSettings();
            bool touched = false;
            const auto& name = lanes[l].name;

            if (std::abs (now.volumeDb - before.volumeDb) >= 0.1f)
            {
                touched = true;
                const float d = now.volumeDb - before.volumeDb;
                bigs.push_back ({ std::abs (d), "turned the " + name + (d < 0 ? " down " : " up ") + juce::String (std::abs (d), 1) + " dB" });
            }
            for (int i = 0; i < now.numBands; ++i)
            {
                const auto& b = now.bands[i];
                const int bi = before.findBand (b.getKey());
                const float d = b.gainDb - (bi >= 0 ? before.bands[bi].gainDb : 0.0f);
                if (std::abs (d) < 0.1f) continue;
                touched = true;
                juce::String t;
                const auto key = b.getKey();
                if (b.isDynamic())
                {
                    juce::String trig;
                    for (const auto& o : lanes) if (o.uuid == b.getTrigger()) trig = o.name;
                    t = "ducked the " + name + " under the " + trig;
                }
                else if (key.startsWith ("p"))     t = "gave the " + name + " room at " + frequencyText (b.freq);
                else if (d < 0 && b.freq >= 250 && b.freq < 600) t = "trimmed mud from the " + name;
                else if (d < 0 && b.freq < 250)    t = "tamed the low end of the " + name;
                else if (d < 0 && b.freq >= 2000)  t = "smoothed harshness in the " + name;
                else if (d < 0)                    t = "made room by trimming the " + name + " at " + frequencyText (b.freq);
                else if (b.freq < 250)             t = "added weight to the " + name;
                else if (b.freq < 2000)            t = "added warmth to the " + name;
                else if (b.freq < 8000)            t = "added clarity to the " + name;
                else                               t = "added air to the " + name;
                bigs.push_back ({ std::abs (d), t });
            }
            if (touched) ++tracksTouched;
        }

        std::sort (bigs.begin(), bigs.end(), [] (const Big& a, const Big& b) { return a.amount > b.amount; });
        juce::StringArray top;
        for (const auto& b : bigs) if (top.size() < 3 && ! top.contains (b.text)) top.add (b.text);

        juce::String s;
        s << round << (round == 1 ? " round, " : " rounds, ") << totalChanges << (totalChanges == 1 ? " small change on " : " small changes on ")
          << tracksTouched << (tracksTouched == 1 ? " track." : " tracks.");
        if (top.size() > 0)
        {
            auto first = top[0]; first = first.substring (0, 1).toUpperCase() + first.substring (1);
            top.set (0, first);
            s << " Biggest ones: " << phrases::joinNames (top) << ".";
        }
        Curve ref;
        if (hasStartDiff && engine.getReferenceCurve (ref))
        {
            int ok = 0;
            for (auto d : nowDiff) if (std::abs (d) <= kBalancedDb) ++ok;
            s << " Your mix now matches the reference in " << ok << " of 7 bands.";
        }
        return s;
    }

    //==========================================================================
    void Matcher::undo (MatchKind k)
    {
        if (running) finish ("Stopped.");
        auto& lanes = engine.getLanesMutable();
        for (auto& l : lanes)
        {
            if (k == MatchKind::volume) l.fix.volumeDb = 0.0f;
            else { l.fix.numBands = 0; l.fix.makeupDb = 0.0f; for (auto& b : l.fix.bands) b = FixBand(); }
        }
        history.clear();
        hasBefore = false;
        engine.writeFixesToSends();
        log.insert (0, k == MatchKind::volume ? "Undid the volume changes." : "Undid the EQ fixes. Tracks are gliding back to untouched.");
    }

    void Matcher::backOneRound()
    {
        if (history.empty()) return;
        auto prev = history.back();
        history.pop_back();
        auto& lanes = engine.getLanesMutable();
        for (size_t l = 0; l < lanes.size() && l < prev.size(); ++l) lanes[l].fix = prev[l];
        engine.writeFixesToSends();
        round = std::max (0, round - 1);
        if (! scoreHistory.empty()) scoreHistory.pop_back();
        log.insert (0, "Went back one round.");
    }

    float Matcher::compareGainDb() const
    {
        const auto m = buildModel();
        const auto withFix = predictMix (m, currentFixes());
        std::vector<FixSettings> none (currentFixes().size());
        const auto without = predictMix (m, none);
        const double a = kWeightedSum (withFix), b = kWeightedSum (without);
        if (a <= 0 || b <= 0) return 0.0f;
        return juce::jlimit (-12.0f, 12.0f, powerToDb (a) - powerToDb (b));
    }

    MatchStatus Matcher::getStatus() const
    {
        MatchStatus s;
        s.running = running; s.paused = paused && running; s.finished = finished;
        s.kind = kind; s.lastKind = lastKind;
        s.round = round; s.maxRounds = kMaxRounds;
        s.scoreStart = scoreStart; s.scoreNow = scoreNow;
        s.secondsToNext = running ? std::max (0.0f, roundInterval (engine.isEco()) - (float) sinceRound) : 0.0f;
        s.scoreHistory = scoreHistory;
        s.startDiff = startDiff; s.nowDiff = nowDiff; s.hasStartDiff = hasStartDiff;
        s.stopMessage = stopMessage; s.summary = summary;
        s.log = log;
        s.canBackRound = ! history.empty() && ! running;
        for (const auto& l : engine.getLanes())
        {
            s.hasEqFixes = s.hasEqFixes || l.fix.hasEq() || std::abs (l.fix.makeupDb) > 0.001f;
            s.hasVolumeFixes = s.hasVolumeFixes || std::abs (l.fix.volumeDb) > 0.001f;
        }
        s.summaryCounter = summaryCounter;
        return s;
    }
}
