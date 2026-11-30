#include "FixEngine.h"
#include <algorithm>
#include <set>

namespace mm
{
using namespace phrases;

juce::String displayName (const TrackInfo& t)
{
    return t.name.isNotEmpty() ? t.name : juce::String ("Unnamed track");
}

double FixEngine::balanceScore (int s, float diff)
{
    return juce::jmax (0.0, (double) std::abs (diff) - 1.5) * 2.0 * juce::jmax (0.5f, earWeightForSummary (s));
}

namespace
{
const char* summaryNoun (int s)
{
    static const char* n[] = { "The sub", "The low end", "The low-mids", "The mids", "The high-mids", "The presence range", "The air band" };
    // (plural nouns take "are": see isOrAre)
    return n[s];
}

const char* isOrAre (int s) { return (s == LowMid || s == Mid || s == HighMid) ? " are " : " is "; }

float levelAt (const TrackInfo& t, int band) { return t.avgDb[(size_t) band]; }

float lowTriggerLevel (const TrackInfo& t, double freq)
{
    double p = 0;
    for (int b = 0; b < kNumBands; ++b)
        if (freq >= 250.0 ? true : bandCentres()[(size_t) b] <= 160.0)
            p += dbToPower (t.avgDb[(size_t) b]);
    return powerToDb (p);
}

float qForBands (int bandLo, int bandHi)
{
    const double octaves = (bandHi - bandLo + 1) / 3.0;
    return (float) juce::jlimit (0.5, 1.6, 0.7 / octaves);
}

juce::String pct (float share) { return juce::String (juce::roundToInt (share * 100.0f)) + "%"; }

juce::String joinNames (const juce::StringArray& names)
{
    if (names.size() <= 1)
        return names.joinIntoString ("");
    auto copy = names;
    auto last = copy[copy.size() - 1];
    copy.remove (copy.size() - 1);
    return copy.joinIntoString (", ") + " and " + last;
}
} // namespace

EngineOutput FixEngine::build (const EngineInput& in)
{
    EngineOutput out;
    rotator.beginPass();
    const int numTracks = (int) in.tracks.size();
    out.showNoSendsHint = numTracks == 0;

    // ---- energy shares per band and summary band
    for (int b = 0; b < kNumBands; ++b)
    {
        double total = 0;
        for (auto& t : in.tracks)
            total += dbToPower (t.avgDb[(size_t) b]);
        for (int t = 0; t < numTracks; ++t)
        {
            const float share = total > 0 ? (float) (dbToPower (in.tracks[(size_t) t].avgDb[(size_t) b]) / total) : 0.0f;
            if (share >= 0.01f)
                out.bandShares[(size_t) b].push_back ({ t, share });
        }
        std::sort (out.bandShares[(size_t) b].begin(), out.bandShares[(size_t) b].end(), [] (auto& x, auto& y) { return x.second > y.second; });
    }
    for (int s = 0; s < kNumSummaryBands; ++s)
    {
        const auto& info = summaryBands()[(size_t) s];
        std::vector<double> perTrack ((size_t) numTracks, 0.0);
        double total = 0;
        for (int t = 0; t < numTracks; ++t)
            for (int b = info.firstBand; b <= info.lastBand; ++b)
            {
                const auto p = dbToPower (in.tracks[(size_t) t].avgDb[(size_t) b]);
                perTrack[(size_t) t] += p;
                total += p;
            }
        for (int t = 0; t < numTracks; ++t)
        {
            const float share = total > 0 ? (float) (perTrack[(size_t) t] / total) : 0.0f;
            if (share >= 0.01f)
                out.summaryShares[(size_t) s].push_back ({ t, share });
        }
        std::sort (out.summaryShares[(size_t) s].begin(), out.summaryShares[(size_t) s].end(), [] (auto& x, auto& y) { return x.second > y.second; });
    }

    std::set<int> consumedRegions;

    // ---- masked: a band is lacking because a vocal/lead is being covered
    std::array<int, kNumSummaryBands> maskedRegionForBand;
    maskedRegionForBand.fill (-1);
    if (in.hasReference && in.mixValid)
    {
        for (int s = Low; s < kNumSummaryBands; ++s)
        {
            const float d = in.diff[(size_t) s];
            if (severityFor (d) == Severity::Balanced || d > 0)
                continue;
            const auto& info = summaryBands()[(size_t) s];
            for (int ri = 0; ri < (int) in.regions.size(); ++ri)
            {
                const auto& r = in.regions[(size_t) ri];
                if (consumedRegions.count (ri) || r.bandHi < info.firstBand || r.bandLo > info.lastBand)
                    continue;
                const auto& quiet = in.tracks[(size_t) r.trackB];
                const auto& loud = in.tracks[(size_t) r.trackA];
                const bool quietIsLead = isVocal (quiet.instrument) || quiet.instrument == Instrument::Lead;
                if (quietIsLead && ! isVocal (loud.instrument))
                {
                    maskedRegionForBand[(size_t) s] = ri;
                    consumedRegions.insert (ri);
                    break;
                }
            }
        }
    }

    // ---- clash items (track-level)
    std::map<int, std::vector<int>> crowding;
    for (int ri = 0; ri < (int) in.regions.size(); ++ri)
    {
        const auto& r = in.regions[(size_t) ri];
        const double c = r.centreHz();
        if (c >= 125.0 && c <= 800.0)
            crowding[r.trackA].push_back (ri);
    }
    std::set<int> crowdRegions;
    for (auto& [t, regs] : crowding)
    {
        std::set<int> partners;
        for (int ri : regs)
            partners.insert (in.regions[(size_t) ri].trackB);
        if (partners.size() >= 3)
            for (int ri : regs)
                crowdRegions.insert (ri);
    }

    for (int ri = 0; ri < (int) in.regions.size(); ++ri)
    {
        if (consumedRegions.count (ri))
            continue;
        const auto& r = in.regions[(size_t) ri];
        const auto& ta = in.tracks[(size_t) r.trackA];
        const auto& tb = in.tracks[(size_t) r.trackB];
        const auto ia = ta.instrument, ib = tb.instrument;

        int protect = r.trackB, yield = r.trackA; // default: cut the louder one to uncover the quieter one
        if (protectPriority (ia) > protectPriority (ib)) { protect = r.trackA; yield = r.trackB; }
        else if (protectPriority (ib) > protectPriority (ia)) { protect = r.trackB; yield = r.trackA; }
        const auto& tp = in.tracks[(size_t) protect];
        const auto& ty = in.tracks[(size_t) yield];
        const float protectMinusYield = protect == r.trackA ? r.meanDiffDb : -r.meanDiffDb;
        const float cut = -juce::jlimit (1.5f, kRecommendedMaxGainDb, 7.0f - protectMinusYield);
        const float boost = juce::jlimit (1.0f, 2.0f, std::abs (cut) * 0.4f);
        const auto f = (float) r.centreHz();
        const auto fText = formatFrequency (f);

        EqMove m;
        m.track = yield;
        m.freq = f;
        m.gain = cut;
        m.q = qForBands (r.bandLo, r.bandHi);
        m.dynamic = r.intermittent;
        m.type = r.intermittent ? BandType::DynamicBell : BandType::Bell;
        if (m.dynamic)
        {
            m.triggerTrack = protect;
            m.threshold = juce::jlimit (-60.0f, -6.0f, lowTriggerLevel (tp, f) - 6.0f);
        }
        m.moveKey = "clash|" + r.key + "|" + ty.key;

        // choose wording
        ClashKind kind = ClashKind::Generic;
        juce::String nameA = displayName (ta), nameB = displayName (tb);
        const bool kickBass = (ia == Instrument::Kick && ib == Instrument::Bass) || (ia == Instrument::Bass && ib == Instrument::Kick);
        if (kickBass)
        {
            kind = ClashKind::KickBass;
            if (ia == Instrument::Bass) std::swap (nameA, nameB); // kick first
        }
        else if ((isLowEnd (ia) || isLowEnd (ib)) && r.centreHz() < 300.0)
            kind = ClashKind::LowEnd;
        else if (isVocal (ia) != isVocal (ib))
        {
            const bool vocalIsA = isVocal (ia);
            const auto& vocal = vocalIsA ? ta : tb;
            const auto& other = vocalIsA ? tb : ta;
            const float vocalMinusOther = vocalIsA ? r.meanDiffDb : -r.meanDiffDb;
            if (vocalMinusOther <= 3.0f)
            {
                kind = ClashKind::VocalBuried;
                nameA = displayName (vocal);
                nameB = displayName (other);
            }
        }
        else if (isVocal (ia) && isVocal (ib))
            kind = ClashKind::VocalVocal;
        else if (ia == ib && ia != Instrument::Unknown)
            kind = ClashKind::SameKind;
        else if (ia == Instrument::Unknown && ib == Instrument::Unknown)
            kind = ClashKind::Neutral;

        const auto vKey = "v" + r.key;
        const int variant = rotator.pick (vKey);
        const bool haveSections = ! r.sections.isEmpty() && ! r.inAllSections;
        const float pctTime = r.bothActiveSeconds > 0 ? (float) (r.clashSeconds / r.bothActiveSeconds) : 0.0f;
        const std::map<juce::String, juce::String> values {
            { "A", nameA }, { "B", nameB }, { "range", r.rangeText() }, { "sections", sectionsText (r.sections) },
            { "pct", juce::String (juce::roundToInt (pctTime * 100.0f)) } };

        juce::String headline = r.intermittent ? fill (intermittentHeadline (haveSections, variant), values)
                                               : fill (clashHeadline (kind, variant), values);
        if (! r.intermittent && haveSections)
            headline << " It happens in the " << sectionsText (r.sections) << ".";

        juce::String practical;
        if (kickBass)
            practical = r.intermittent
                            ? "Use a dynamic EQ cut on " + displayName (ty) + " triggered by " + displayName (tp)
                                  + ", or give each its own space (kick around 60 Hz, bass around 90 Hz)."
                            : "Cut " + displayName (ty) + " about " + gainText (cut) + " at " + fText
                                  + ", or give each its own space (kick around 60 Hz, bass around 90 Hz).";
        else if (r.intermittent)
            practical = "Use a dynamic EQ cut of about " + gainText (cut) + " on " + displayName (ty) + " at " + fText
                        + ", triggered by " + displayName (tp) + ", so it only dips when they collide. See the MaskMap tab for when it happens.";
        else
            practical = "Cut " + displayName (ty) + " about " + gainText (cut) + " at " + fText + ", or boost " + displayName (tp)
                        + " about " + gainText (boost) + " there. See the MaskMap tab for when it happens.";

        FixItem item;
        item.key = r.key;
        item.kind = ItemKind::Clash;
        item.score = r.score;
        item.regionKey = r.key;
        item.dynamicSuggested = r.intermittent;
        item.moves.push_back (m);
        item.tracks = { r.trackA, r.trackB };
        juce::String where = haveSections ? " in the " + sectionsText (r.sections)
                                          : (r.intermittent ? juce::String (" some of the time") : juce::String());
        item.text = displayName (ta) + " and " + displayName (tb) + " are clashing at " + r.rangeText() + where + ". " + practical;
        item.text = item.text.replace (" See the MaskMap tab for when it happens.", "");
        out.fixes.push_back (item);

        if (crowdRegions.count (ri) == 0)
        {
            Verdict v;
            v.key = vKey;
            v.headline = capitaliseFirst (headline);
            v.practical = practical;
            v.score = r.score;
            v.trackLevel = true;
            v.regionKey = r.key;
            v.fixKey = item.key;
            v.tracks = item.tracks;
            v.severity = r.meanStrength > 0.7f ? Severity::Way : (r.meanStrength > 0.45f ? Severity::Clearly : Severity::Slightly);
            out.verdicts.push_back (v);
        }
    }

    // ---- crowding ("the Pad is filling up the whole low-mid range")
    for (auto& [t, regs] : crowding)
    {
        std::set<int> partners;
        double score = 0, logF = 0;
        for (int ri : regs)
        {
            partners.insert (in.regions[(size_t) ri].trackB);
            score += in.regions[(size_t) ri].score;
            logF += std::log (in.regions[(size_t) ri].centreHz());
        }
        if (partners.size() < 3)
            continue;
        const auto& tt = in.tracks[(size_t) t];
        const float f = (float) std::exp (logF / (double) regs.size());
        juce::StringArray others;
        for (int p : partners)
            others.add (displayName (in.tracks[(size_t) p]));
        const auto key = "crowd|" + tt.key;
        const int variant = rotator.pick ("v" + key);

        FixItem item;
        item.key = key;
        item.kind = ItemKind::Crowding;
        item.score = score * 0.8;
        EqMove m;
        m.track = t;
        m.type = BandType::Bell;
        m.freq = f;
        m.gain = -3.0f;
        m.q = 0.7f;
        m.moveKey = key;
        item.moves.push_back (m);
        item.tracks = { t };
        item.text = displayName (tt) + " is crowding " + joinNames (others) + " in the low-mids. A wide 3 dB cut on "
                    + displayName (tt) + " around " + formatFrequency (f) + " frees up space for all of them.";
        out.fixes.push_back (item);

        Verdict v;
        v.key = "v" + key;
        v.headline = capitaliseFirst (fill (clashHeadline (ClashKind::PadEverything, variant),
                                            { { "A", displayName (tt) }, { "B", joinNames (others) }, { "range", "low-mid" } }));
        v.practical = "Cut " + displayName (tt) + " about 3 dB around " + formatFrequency (f) + " with a wide bell. See the MaskMap tab for where it overlaps.";
        v.score = item.score;
        v.trackLevel = true;
        v.regionKey = in.regions[(size_t) regs.front()].key;
        v.fixKey = key;
        v.tracks = { t };
        v.severity = Severity::Clearly;
        out.verdicts.push_back (v);
    }

    // ---- tonal balance vs reference
    int problems = 0;
    if (in.hasReference && in.mixValid)
    {
        for (int s = 0; s < kNumSummaryBands; ++s)
        {
            const float d = in.diff[(size_t) s];
            const auto sev = severityFor (d);
            if (sev == Severity::Balanced)
                continue;
            ++problems;
            const bool over = d > 0;
            const auto& info = summaryBands()[(size_t) s];
            const auto bKey = juce::String ("bal|") + info.name + (over ? "|over" : "|under");
            const int variant = rotator.pick ("v" + bKey);
            const double score = balanceScore (s, d);

            // worst 1/3-octave band within the summary band, same direction
            int worst = (info.firstBand + info.lastBand) / 2;
            float worstVal = 0;
            for (int b = info.firstBand; b <= info.lastBand; ++b)
            {
                const float bd = in.bandDiff[(size_t) b];
                if ((over ? bd : -bd) > worstVal) { worstVal = over ? bd : -bd; worst = b; }
            }
            const auto rangeText = formatRange (info.lo, info.hi);

            FixItem item;
            item.key = bKey;
            item.kind = ItemKind::Balance;
            item.score = score;
            item.summaryBand = s;

            Verdict v;
            v.key = "v" + bKey;
            v.score = score;
            v.severity = sev;
            v.summaryBand = s;
            v.fixKey = bKey;

            const int maskedRi = maskedRegionForBand[(size_t) s];
            if (maskedRi >= 0)
            {
                const auto& r = in.regions[(size_t) maskedRi];
                const auto& vocal = in.tracks[(size_t) r.trackB];
                const auto& masker = in.tracks[(size_t) r.trackA];
                const auto f = (float) r.centreHz();
                const float g = juce::jlimit (1.0f, 3.0f, std::abs (d) * 0.7f);
                const float g2 = juce::jlimit (1.0f, 3.0f, r.meanDiffDb + 1.5f);
                EqMove up;
                up.track = r.trackB;
                up.freq = f;
                up.gain = g;
                up.q = 1.0f;
                up.moveKey = "mask|" + r.key + "|up";
                EqMove down;
                down.track = r.trackA;
                down.freq = f;
                down.gain = -g2;
                down.q = qForBands (r.bandLo, r.bandHi);
                down.moveKey = "mask|" + r.key + "|down";
                item.kind = ItemKind::Masked;
                item.moves = { up, down };
                item.tracks = { r.trackB, r.trackA };
                item.regionKey = r.key;
                item.score = score + r.score * 0.5;
                item.text = "Mix is lacking " + rangeText + ". Boost " + displayName (vocal) + " about " + gainText (g) + " at "
                            + formatFrequency (f) + ". " + displayName (masker) + " is masking it there, so cut " + displayName (masker)
                            + " about " + gainText (g2) + " at " + formatFrequency (f) + " too.";
                v.headline = capitaliseFirst (fill (maskedHeadline (variant), { { "A", displayName (vocal) }, { "B", displayName (masker) }, { "range", r.rangeText() } }));
                v.practical = "Boost " + displayName (vocal) + " about " + gainText (g) + " at " + formatFrequency (f) + ", and cut "
                              + displayName (masker) + " about " + gainText (g2) + " there. See the MaskMap tab for when it happens.";
                v.trackLevel = true;
                v.regionKey = r.key;
                v.tracks = item.tracks;
                v.score = item.score;
            }
            else
            {
                juce::String headline = balanceHeadline (s, over, sev, variant);
                const auto& shares = out.summaryShares[(size_t) s];
                std::vector<std::pair<int, float>> culprits;
                for (auto& sh : shares)
                    if (sh.second >= 0.15f && culprits.size() < 3)
                        culprits.push_back (sh);

                if (culprits.empty())
                {
                    v.practical = balancePracticalMixBus (s, over, d, variant);
                    item.text = juce::String (summaryNoun (s)) + isOrAre (s) + (over ? "excessive at " : "lacking at ") + rangeText + ". "
                                + v.practical;
                }
                else
                {
                    if (over)
                    {
                        juce::StringArray parts;
                        for (auto& c : culprits)
                            parts.add (displayName (in.tracks[(size_t) c.first]) + " (" + pct (c.second) + ")");
                        headline << " It's mostly the " << joinNames (parts) << ".";
                    }

                    // move type: shelves when the problem runs from the bottom / to the top
                    bool runFromBottom = s <= Low, runToTop = s >= Presence;
                    for (int k = 0; k <= s && runFromBottom; ++k)
                        runFromBottom = severityFor (in.diff[(size_t) k]) != Severity::Balanced && ((in.diff[(size_t) k] > 0) == over);
                    for (int k = s; k < kNumSummaryBands && runToTop; ++k)
                        runToTop = severityFor (in.diff[(size_t) k]) != Severity::Balanced && ((in.diff[(size_t) k] > 0) == over);
                    float runMax = std::abs (d);
                    int runEnd = s, runStart = s;
                    if (runFromBottom)
                    {
                        runStart = 0;
                        for (int k = 0; k < kNumSummaryBands && k <= Low; ++k)
                            if (severityFor (in.diff[(size_t) k]) != Severity::Balanced && (in.diff[(size_t) k] > 0) == over)
                            { runMax = juce::jmax (runMax, std::abs (in.diff[(size_t) k])); runEnd = k; }
                            else break;
                    }
                    if (runToTop)
                    {
                        runEnd = kNumSummaryBands - 1;
                        for (int k = kNumSummaryBands - 1; k >= Presence; --k)
                            if (severityFor (in.diff[(size_t) k]) != Severity::Balanced && (in.diff[(size_t) k] > 0) == over)
                            { runMax = juce::jmax (runMax, std::abs (in.diff[(size_t) k])); runStart = k; }
                            else break;
                    }

                    juce::StringArray moveWords;
                    const int maxMoves = over ? 2 : 1;
                    for (int ci = 0; ci < (int) culprits.size() && ci < maxMoves; ++ci)
                    {
                        const auto [t, share] = culprits[(size_t) ci];
                        if (ci > 0 && share < 0.25f)
                            break;
                        EqMove m;
                        m.track = t;
                        const float amount = runFromBottom || runToTop ? runMax : std::abs (d);
                        if (over)
                            m.gain = -juce::jlimit (1.0f, kRecommendedMaxGainDb, amount * juce::jmax (0.6f, share) * 0.85f);
                        else
                            m.gain = juce::jlimit (1.0f, 4.0f, amount * 0.7f);
                        if (runFromBottom)
                        {
                            m.type = BandType::LowShelf;
                            m.freq = (float) juce::jmin (200.0, summaryBands()[(size_t) runEnd].hi * 0.8);
                            m.q = 0.7f;
                            m.moveKey = "shelfL|" + juce::String (over ? "cut|" : "boost|") + in.tracks[(size_t) t].key;
                        }
                        else if (runToTop)
                        {
                            m.type = BandType::HighShelf;
                            m.freq = (float) juce::jmax (3000.0, summaryBands()[(size_t) runStart].lo * 1.2);
                            m.q = 0.7f;
                            m.moveKey = "shelfH|" + juce::String (over ? "cut|" : "boost|") + in.tracks[(size_t) t].key;
                        }
                        else
                        {
                            m.type = BandType::Bell;
                            m.freq = (float) bandCentres()[(size_t) worst];
                            m.q = 0.7f;
                            m.moveKey = bKey + "|" + in.tracks[(size_t) t].key;
                        }
                        item.moves.push_back (m);
                        item.tracks.push_back (t);
                        auto words = describeBand ({ true, m.type, m.freq, m.gain, m.q });
                        moveWords.add (words.replace ("Cut ", "cut ").replace ("Boost ", "boost ").replace ("Low shelf", "low shelf").replace ("High shelf", "high shelf")
                                       + " on " + displayName (in.tracks[(size_t) t]));
                    }

                    const auto& top = in.tracks[(size_t) culprits[0].first];
                    if (over)
                        v.practical = capitaliseFirst (joinNames (moveWords)) + ". "
                                      + (culprits.size() > 1 ? "They're the biggest contributors there." : "It's the biggest contributor there.");
                    else
                        v.practical = capitaliseFirst (joinNames (moveWords)) + ". " + displayName (top) + " carries most of that range.";

                    item.text = juce::String (summaryNoun (s)) + isOrAre (s) + (over ? "excessive at " : "lacking at ") + rangeText + ". "
                                + (over ? "Biggest contributor is " + displayName (top) + " (" + pct (culprits[0].second) + "). "
                                        : displayName (top) + " carries most of it. ")
                                + capitaliseFirst (joinNames (moveWords)) + ".";
                }
                v.headline = headline;
                v.trackLevel = ! culprits.empty();
                v.tracks = item.tracks;
            }
            out.fixes.push_back (item);
            out.verdicts.push_back (v);
        }
    }

    for (auto& f : out.fixes)
        f.optional = f.score < 2.0;

    std::stable_sort (out.fixes.begin(), out.fixes.end(), [] (auto& a, auto& b) { return a.score > b.score; });
    std::stable_sort (out.verdicts.begin(), out.verdicts.end(), [] (auto& a, auto& b) { return a.score > b.score; });

    if (in.hasReference && in.mixValid && problems == 0 && out.verdicts.empty())
    {
        Verdict v;
        v.key = "vgood";
        v.positive = true;
        v.headline = balancedEverything (rotator.pick ("vgood"));
        v.practical = "Keep an ear on it as the arrangement changes. Capture the whole song to double-check every section.";
        out.verdicts.push_back (v);
    }

    rotator.endPass();
    return out;
}

EqSettings FixEngine::planForTrack (const std::vector<FixItem>& fixes, int track, const std::vector<TrackInfo>& tracks, const EqSettings& base)
{
    std::vector<EqBand> bands;
    for (auto& b : base.bands)
        if (b.isActive())
            bands.push_back (b);

    std::set<juce::String> usedKeys;
    for (auto& item : fixes)
    {
        if (item.done)
            continue;
        for (auto& m : item.moves)
        {
            if (m.track != track || usedKeys.count (m.moveKey))
                continue;
            usedKeys.insert (m.moveKey);

            EqBand nb;
            nb.on = true;
            nb.type = m.type;
            nb.freq = juce::jlimit (20.0f, 20000.0f, m.freq);
            nb.gain = juce::jlimit (-kRecommendedMaxGainDb, kRecommendedMaxGainDb, m.gain);
            nb.q = juce::jlimit (0.3f, 3.0f, m.q);
            nb.threshold = m.threshold;
            nb.recommended = true;
            if (m.dynamic && m.triggerTrack >= 0 && m.triggerTrack < (int) tracks.size())
            {
                nb.triggerId = tracks[(size_t) m.triggerTrack].key;
                nb.triggerName = displayName (tracks[(size_t) m.triggerTrack]);
            }

            bool merged = false;
            for (auto& eb : bands)
            {
                const bool sameFamily = eb.type == nb.type;
                const bool close = std::abs (std::log2 (eb.freq / nb.freq)) < 0.5f
                                   || nb.type == BandType::LowShelf || nb.type == BandType::HighShelf;
                if (! sameFamily || ! close || isCutType (nb.type))
                    continue;
                const float g1 = eb.gain, g2 = nb.gain;
                float g;
                if ((g1 >= 0) == (g2 >= 0))
                    g = (g1 >= 0 ? 1.0f : -1.0f) * (juce::jmax (std::abs (g1), std::abs (g2)) + 0.3f * juce::jmin (std::abs (g1), std::abs (g2)));
                else
                    g = g1 + g2;
                eb.gain = juce::jlimit (-kRecommendedMaxGainDb, kRecommendedMaxGainDb, g);
                eb.freq = std::sqrt (eb.freq * nb.freq);
                eb.q = juce::jmin (eb.q, nb.q);
                eb.recommended = true;
                if (nb.type == BandType::DynamicBell)
                {
                    eb.triggerId = nb.triggerId;
                    eb.triggerName = nb.triggerName;
                    eb.threshold = nb.threshold;
                }
                merged = true;
                break;
            }
            if (! merged)
                bands.push_back (nb);
        }
    }

    if ((int) bands.size() > kNumEqBands)
    {
        std::stable_sort (bands.begin(), bands.end(), [] (const EqBand& a, const EqBand& b)
        {
            const float wa = isCutType (a.type) ? 100.0f : std::abs (a.gain);
            const float wb = isCutType (b.type) ? 100.0f : std::abs (b.gain);
            return wa > wb;
        });
        bands.resize ((size_t) kNumEqBands);
    }
    std::stable_sort (bands.begin(), bands.end(), [] (const EqBand& a, const EqBand& b) { return a.freq < b.freq; });

    EqSettings out;
    for (size_t i = 0; i < bands.size(); ++i)
        out.bands[i] = bands[i];
    return out;
}
} // namespace mm
