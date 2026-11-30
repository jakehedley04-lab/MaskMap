#include "TestHelpers.h"
#include "Core/MixAnalyser.h"
#include "Core/FixEngine.h"
#include "Main/ReferenceLoader.h"

using namespace mm;
using namespace mmtest;

namespace
{
Curve analyse (const juce::AudioBuffer<float>& b, double sr)
{
    return ReferenceLoader::analyseBuffer (b, sr, "test").curve;
}

SummaryArray diffOf (const Curve& mix, const Curve& ref)
{
    auto m = summarise (mix.db), r = summarise (ref.db);
    SummaryArray d {};
    for (int s = 0; s < kNumSummaryBands; ++s)
        d[(size_t) s] = m[(size_t) s] - r[(size_t) s];
    return d;
}

EngineOutput frequencyOnlyVerdicts (const Curve& mix, const Curve& ref)
{
    FixEngine engine;
    EngineInput in;
    in.hasReference = true;
    in.mixValid = true;
    in.diff = diffOf (mix, ref);
    for (int b = 0; b < kNumBands; ++b)
        in.bandDiff[(size_t) b] = mix.db[(size_t) b] - ref.db[(size_t) b];
    return engine.build (in);
}
} // namespace

class BandTests : public juce::UnitTest
{
public:
    BandTests() : juce::UnitTest ("Band grouping", "core") {}
    void runTest() override
    {
        beginTest ("31 third-octave bands from 20 Hz to 20 kHz, 7 summary bands cover all of them");
        expectEquals ((int) bandCentres().size(), 31);
        expectWithinAbsoluteError (bandCentres().front(), 20.0, 0.01);
        expectWithinAbsoluteError (bandCentres().back(), 20000.0, 0.01);
        int covered = 0;
        for (int s = 0; s < kNumSummaryBands; ++s)
            covered += summaryBands()[(size_t) s].lastBand - summaryBands()[(size_t) s].firstBand + 1;
        expectEquals (covered, 31);
        expectEquals (summaryBandForBand (bandForFrequency (40)), (int) Sub);
        expectEquals (summaryBandForBand (bandForFrequency (100)), (int) Low);
        expectEquals (summaryBandForBand (bandForFrequency (315)), (int) LowMid);
        expectEquals (summaryBandForBand (bandForFrequency (1000)), (int) Mid);
        expectEquals (summaryBandForBand (bandForFrequency (3000)), (int) HighMid);
        expectEquals (summaryBandForBand (bandForFrequency (5000)), (int) Presence);
        expectEquals (summaryBandForBand (bandForFrequency (12000)), (int) Air);

        for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0 })
        {
            beginTest ("Sine tones land in the right band at " + juce::String (sr));
            for (double f : { 63.0, 250.0, 1000.0, 4000.0, 12500.0 })
            {
                auto tone = sine (f, 1.0, sr, 1, 0.5f);
                BandAnalyser a;
                const int order = BandAnalyser::fftOrderFor (sr);
                a.prepare (sr, order, (1 << order) / 2, 1);
                BandArray last {};
                const float* ch[1] = { tone.getReadPointer (0) };
                a.push (ch, 1, tone.getNumSamples(), [&] (juce::int64, const BandArray& p) { last = p; });
                int best = 0;
                double total = 0;
                for (int b = 0; b < kNumBands; ++b)
                {
                    total += last[(size_t) b];
                    if (last[(size_t) b] > last[(size_t) best]) best = b;
                }
                expectEquals (best, bandForFrequency (f), "peak band for " + juce::String (f) + " Hz");
                // power calibration: a 0.5 amplitude sine has mean square 0.125
                expectWithinAbsoluteError (10.0 * std::log10 (total), 10.0 * std::log10 (0.125), 0.5, "calibrated power");
            }
        }

        beginTest ("Pink noise is roughly flat across the 1/3-octave bands");
        auto pink = pinkNoise (20.0, 48000.0, 1, 7);
        auto c = analyse (pink, 48000.0);
        expect (c.valid);
        float mn = 1e9f, mx = -1e9f;
        for (int b = 3; b < 29; ++b)
        {
            mn = juce::jmin (mn, c.db[(size_t) b]);
            mx = juce::jmax (mx, c.db[(size_t) b]);
        }
        expectLessThan (mx - mn, 3.0f, "pink noise spread (dB)");
    }
};

class LoudnessTests : public juce::UnitTest
{
public:
    LoudnessTests() : juce::UnitTest ("LUFS (BS.1770)", "core") {}
    void runTest() override
    {
        for (double sr : { 44100.0, 48000.0, 96000.0 })
        {
            beginTest ("Stereo 1 kHz sine at -23 dBFS reads -23 LUFS @ " + juce::String (sr));
            auto s = sine (1000.0, 10.0, sr, 2, juce::Decibels::decibelsToGain (-23.0f));
            LoudnessMeter m;
            m.prepare (sr, 2);
            std::vector<double> powers;
            std::array<LoudnessMeter::SubBlock, 512> out {};
            for (int pos = 0; pos < s.getNumSamples(); pos += 4096)
            {
                const int n = juce::jmin (4096, s.getNumSamples() - pos);
                const float* ch[2] = { s.getReadPointer (0, pos), s.getReadPointer (1, pos) };
                const int made = m.process (ch, 2, n, out.data(), (int) out.size());
                for (int i = 0; i < made; ++i)
                    powers.push_back (out[(size_t) i].sumPower);
            }
            expectWithinAbsoluteError (LoudnessMeter::integratedLufs (powers), -23.0, 0.15);
        }

        beginTest ("Gating ignores silence (absolute gate)");
        {
            const double sr = 48000.0;
            auto s = sine (1000.0, 20.0, sr, 2, juce::Decibels::decibelsToGain (-20.0f));
            for (int c = 0; c < 2; ++c)
                s.clear (c, (int) (10 * sr), (int) (10 * sr)); // second half silent
            LoudnessMeter m;
            m.prepare (sr, 2);
            std::vector<double> powers;
            std::array<LoudnessMeter::SubBlock, 512> out {};
            for (int pos = 0; pos < s.getNumSamples(); pos += 4096)
            {
                const int n = juce::jmin (4096, s.getNumSamples() - pos);
                const float* ch[2] = { s.getReadPointer (0, pos), s.getReadPointer (1, pos) };
                const int made = m.process (ch, 2, n, out.data(), (int) out.size());
                for (int i = 0; i < made; ++i)
                    powers.push_back (out[(size_t) i].sumPower);
            }
            expectWithinAbsoluteError (LoudnessMeter::integratedLufs (powers), -20.0, 0.2);
        }

        beginTest ("Curves are loudness normalised: the same material at different levels gives the same curve");
        {
            auto a = pinkNoise (10.0, 48000.0, 2, 3, -30.0f);
            auto b = pinkNoise (10.0, 48000.0, 2, 3, -12.0f);
            auto ca = analyse (a, 48000.0), cb = analyse (b, 48000.0);
            for (int k = 0; k < kNumBands; ++k)
                expectWithinAbsoluteError (ca.db[(size_t) k], cb.db[(size_t) k], 0.1f);
        }

        beginTest ("Silent gaps don't skew the average (frames below -60 LUFS short-term are skipped)");
        {
            auto a = pinkNoise (16.0, 48000.0, 2, 11);
            auto gappy = a;
            for (int c = 0; c < 2; ++c)
                gappy.clear (c, 4 * 48000, 6 * 48000); // 6 s of silence in the middle
            auto ca = analyse (a, 48000.0), cg = analyse (gappy, 48000.0);
            for (int k = 2; k < kNumBands; ++k)
                expectWithinAbsoluteError (ca.db[(size_t) k], cg.db[(size_t) k], 0.75f);
        }

        beginTest ("Averaging up to 3 references averages their curves and loudness");
        {
            Curve a, b;
            a.valid = b.valid = true;
            a.lufs = -10.0f; b.lufs = -14.0f;
            a.db.fill (-20.0f); b.db.fill (-24.0f);
            auto avg = Curve::average ({ a, b });
            expectWithinAbsoluteError (avg.lufs, -12.0f, 0.001f);
            expectWithinAbsoluteError (avg.db[10], -22.0f, 0.001f);
            auto round = Curve::fromString (avg.toString());
            expect (round.valid);
            expectWithinAbsoluteError (round.db[10], -22.0f, 0.01f);
        }

        beginTest ("Mono and stereo versions of the same material compare as equal");
        {
            auto mono = pinkNoise (10.0, 48000.0, 1, 5);
            juce::AudioBuffer<float> stereo (2, mono.getNumSamples());
            stereo.copyFrom (0, 0, mono, 0, 0, mono.getNumSamples());
            stereo.copyFrom (1, 0, mono, 0, 0, mono.getNumSamples());
            auto cm = analyse (mono, 48000.0), cs = analyse (stereo, 48000.0);
            for (int k = 0; k < kNumBands; ++k)
                expectWithinAbsoluteError (cm.db[(size_t) k], cs.db[(size_t) k], 0.1f);
        }
    }
};

class SeverityTests : public juce::UnitTest
{
public:
    SeverityTests() : juce::UnitTest ("Severity thresholds", "core") {}
    void runTest() override
    {
        beginTest ("Thresholds");
        expect (severityFor (0.0f) == Severity::Balanced);
        expect (severityFor (1.5f) == Severity::Balanced);
        expect (severityFor (-1.5f) == Severity::Balanced);
        expect (severityFor (1.6f) == Severity::Slightly);
        expect (severityFor (-3.0f) == Severity::Slightly);
        expect (severityFor (3.1f) == Severity::Clearly);
        expect (severityFor (-6.0f) == Severity::Clearly);
        expect (severityFor (6.1f) == Severity::Way);
        expect (severityFor (-12.0f) == Severity::Way);

        beginTest ("Low-passed reference vs full-range mix: the mix is brighter than the reference");
        {
            auto ref = pinkNoise (12.0, 48000.0, 2, 21);
            lowPass (ref, 4000.0, 48000.0, 2);
            auto mix = pinkNoise (12.0, 48000.0, 2, 22);
            auto cr = analyse (ref, 48000.0), cm = analyse (mix, 48000.0);
            auto d = diffOf (cm, cr);
            expect (severityFor (d[Air]) == Severity::Way && d[Air] > 0, "Air should be way over: " + juce::String (d[Air]));
            expect (d[Presence] > 1.5f, "Presence over: " + juce::String (d[Presence]));
            expect (d[Air] > d[Mid] + 6.0f, "top end clearly brighter than the mids (Mid " + juce::String (d[Mid]) + ")");
            auto out = frequencyOnlyVerdicts (cm, cr);
            expect (! out.verdicts.empty());
            expectEquals (out.verdicts.front().summaryBand, (int) Air, "worst problem first");
        }

        beginTest ("+8 dB low shelf vs flat pink noise -> 'way too low-heavy'");
        {
            auto ref = pinkNoise (12.0, 48000.0, 2, 31);
            auto mix = pinkNoise (12.0, 48000.0, 2, 32);
            EqBand shelf;
            shelf.on = true;
            shelf.type = BandType::LowShelf;
            shelf.freq = 150.0f;
            shelf.gain = 8.0f;
            shelf.q = 0.707f;
            applyBand (mix, shelf, 48000.0);
            auto cr = analyse (ref, 48000.0), cm = analyse (mix, 48000.0);
            auto d = diffOf (cm, cr);
            logMessage ("Sub " + juce::String (d[Sub], 2) + " dB, Low " + juce::String (d[Low], 2) + " dB");
            auto out = frequencyOnlyVerdicts (cm, cr);
            bool found = false;
            for (auto& v : out.verdicts)
                if ((v.summaryBand == Sub || v.summaryBand == Low) && v.severity == Severity::Way
                    && v.headline.containsIgnoreCase ("way too low-heavy"))
                    found = true;
            expect (found, "expected a 'way too low-heavy' verdict");
            expect (out.showNoSendsHint, "no Sends -> hint");
        }

        beginTest ("Everything balanced -> positive verdict");
        {
            auto a = pinkNoise (10.0, 48000.0, 2, 41), b = pinkNoise (10.0, 48000.0, 2, 42);
            auto out = frequencyOnlyVerdicts (analyse (a, 48000.0), analyse (b, 48000.0));
            expectEquals ((int) out.verdicts.size(), 1);
            expect (out.verdicts.front().positive);
        }

        beginTest ("Phrasing rotates when a verdict reappears, but stays stable while it persists");
        {
            FixEngine engine;
            EngineInput in;
            in.hasReference = in.mixValid = true;
            in.diff[LowMid] = 4.0f;
            auto first = engine.build (in).verdicts.front().headline;
            expectEquals (engine.build (in).verdicts.front().headline, first);
            EngineInput balanced = in;
            balanced.diff[LowMid] = 0.0f;
            engine.build (balanced);
            auto again = engine.build (in).verdicts.front().headline;
            expect (again != first, "should use a different phrasing next time");
        }
    }
};

class CollisionTests : public juce::UnitTest
{
public:
    CollisionTests() : juce::UnitTest ("Collision detection", "core") {}
    void runTest() override
    {
        beginTest ("Masking cell rule");
        ClashParams p;
        expect (isMaskingCell (-20, -24, -20, p));
        expect (! isMaskingCell (-20, -27, -20, p), "more than 6 dB apart");
        expect (! isMaskingCell (-34, -36, -20, p), "both more than 12 dB below the loudest");

        beginTest ("Two tracks overlapping in one region -> one clash region in the right bands");
        std::vector<BandArray> a (100), b (100);
        for (int g = 0; g < 100; ++g)
        {
            a[(size_t) g].fill (-100.0f);
            b[(size_t) g].fill (-100.0f);
            for (int k = 14; k <= 16; ++k)
            {
                a[(size_t) g][(size_t) k] = -20.0f;
                b[(size_t) g][(size_t) k] = -22.0f;
            }
            b[(size_t) g][25] = -10.0f; // b alone up top: no clash
        }
        std::vector<GridColumn> grid;
        for (int g = 0; g < 100; ++g)
            grid.push_back ({ g, g * 0.05, { &a[(size_t) g], &b[(size_t) g] } });
        auto regions = detectClashes (grid, { "A", "B" }, {});
        expectEquals ((int) regions.size(), 1);
        if (! regions.empty())
        {
            expectEquals (regions[0].bandLo, 14);
            expectEquals (regions[0].bandHi, 16);
            expectEquals (regions[0].trackA, 0, "A is louder");
            expect (! regions[0].intermittent);
        }

        beginTest ("A clash only in some frames is flagged as intermittent and mapped to sections");
        for (int g = 0; g < 100; ++g)
            if (g < 50)
                for (int k = 14; k <= 16; ++k)
                    b[(size_t) g][(size_t) k] = -35.0f; // quieter, still "active" but no clash
        std::vector<Section> sections { { 0.0, 2.5, "Verse" }, { 2.5, 5.0, "Chorus" } };
        regions = detectClashes (grid, { "A", "B" }, sections);
        expectEquals ((int) regions.size(), 1);
        if (! regions.empty())
        {
            expect (regions[0].intermittent);
            expect (regions[0].sections.contains ("Chorus") && ! regions[0].sections.contains ("Verse"));
        }
    }
};

static BandTests bandTests;
static LoudnessTests loudnessTests;
static SeverityTests severityTests;
static CollisionTests collisionTests;
