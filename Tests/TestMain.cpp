// MaskMap tests. Run MaskMapTests(.exe): prints results, exits non-zero on failure.
// Optional: MASKMAP_SNAPSHOT_DIR=<folder> saves pictures of the windows.

#include <juce_gui_basics/juce_gui_basics.h>
#include "TestHelpers.h"
#include "PluginEditor.h"
#include "Core/Phrases.h"

static std::shared_ptr<Signal> pinkNoise (int seed) { return std::make_shared<Signal> (seed); }
static std::shared_ptr<Signal> bandNoise (int seed, float lo, float hi, float db = 0)
{
    auto s = std::make_shared<Signal> (seed);
    s->pink = false;
    s->bandLimit (lo, hi).level (db);
    return s;
}

static const Verdict* findVerdict (const MainResults& r, std::function<bool (const Verdict&)> pred)
{
    for (const auto& v : r.verdicts) if (pred (v)) return &v;
    return nullptr;
}

static juce::String allVerdicts (const MainResults& r)
{
    juce::String s;
    for (const auto& v : r.verdicts) s << "  - " << v.text << "\n";
    return s;
}

//==============================================================================
class CoreTests final : public juce::UnitTest
{
public:
    CoreTests() : UnitTest ("Core maths", "MaskMap") {}

    void runTest() override
    {
        beginTest ("Band grouping: a 1 kHz sine lands in the 1 kHz band with the right power");
        for (int order : { 11, 12 })
            for (double sr : { 44100.0, 48000.0 })
            {
                const auto& tools = SpectrumTools::get (order);
                std::vector<float> x ((size_t) tools.size()), scratch ((size_t) tools.size() * 2);
                for (int i = 0; i < tools.size(); ++i) x[(size_t) i] = (float) std::sin (2 * kPi * 1000.0 * i / sr);
                std::array<double, kNumBands> p {};
                tools.bandPowers (x.data(), sr, p.data(), scratch.data());
                int best = 0; double total = 0;
                for (int b = 0; b < kNumBands; ++b) { total += p[(size_t) b]; if (p[(size_t) b] > p[(size_t) best]) best = b; }
                expectEquals (best, 17);
                expectWithinAbsoluteError ((float) powerToDb (total), (float) powerToDb (0.5), 0.5f);   // sine power = 0.5
            }

        beginTest ("Every band gets at least one FFT bin");
        for (int size : { 2048, 4096 })
            for (double sr : { 44100.0, 48000.0, 96000.0 })
            {
                auto t = BinTable::get (size, sr);
                for (int b = 0; b < kNumBands - 1; ++b) expect (t->entries[(size_t) b].last >= t->entries[(size_t) b].first);
            }

        beginTest ("LUFS (BS.1770): 997 Hz sine at 0 dBFS");
        for (int channels : { 1, 2 })
        {
            const double sr = 48000.0;
            const auto pre = design::kPreFilter (sr), rlb = design::kRlbFilter (sr);
            BiquadState s[2][2];
            LoudnessAccumulator acc;
            double ph = 0;
            for (int block = 0; block < 100; ++block)
            {
                double ms = 0;
                for (int i = 0; i < 4800; ++i)
                {
                    const float x = (float) std::sin (ph); ph += 2 * kPi * 997.0 / sr;
                    for (int ch = 0; ch < channels; ++ch) { const float y = s[ch][1].process (rlb, s[ch][0].process (pre, x)); ms += (double) y * y; }
                }
                acc.add100ms (ms / 4800.0);
            }
            expectWithinAbsoluteError (acc.integratedLufs(), channels == 1 ? -3.01f : 0.0f, 0.1f);
        }

        beginTest ("Severity thresholds");
        expectEquals (severityOf (1.0f), 0);
        expectEquals (severityOf (-1.5f), 0);
        expectEquals (severityOf (2.0f), 1);
        expectEquals (severityOf (-2.9f), -1);
        expectEquals (severityOf (4.5f), 2);
        expectEquals (severityOf (6.5f), 3);
        expectEquals (severityOf (-8.0f), -3);

        beginTest ("Instrument detection from names");
        expect (instrumentFromName ("Kick In") == Instrument::Kick);
        expect (instrumentFromName ("Lead Vox") == Instrument::LeadVocal);
        expect (instrumentFromName ("BVs") == Instrument::BackingVocal);
        expect (instrumentFromName ("Bass DI") == Instrument::Bass);
        expect (instrumentFromName ("Rhythm Gtr") == Instrument::Guitar);
        expect (instrumentFromName ("Chords") == Instrument::Keys);
        expect (instrumentFromName ("Audio 7") == Instrument::Unknown);

        beginTest ("Sharing a change across tracks follows their contribution");
        {
            auto c = rules::distribute ({ 0.42f, 0.31f, 0.18f }, { 1.0f, 0.31f / 0.42f, 0.18f / 0.42f }, -2.0f);
            expect (c[0] < c[1] && c[1] < c[2] && c[2] < 0.0f);
        }
    }
};

//==============================================================================
class PassThroughTests final : public juce::UnitTest
{
public:
    PassThroughTests() : UnitTest ("Pass-through", "MaskMap") {}

    void runTest() override
    {
        SharedAnalysisThread::setManualMode (true);
        for (auto mode : { Mode::Send, Mode::Main })
            for (int channels : { 1, 2 })
                for (double sr : { 44100.0, 96000.0, 192000.0 })
                {
                    beginTest (juce::String ("Bit-identical without fixes, ") + modeToString (mode) + ", " + juce::String (channels) + " ch, " + juce::String ((int) sr) + " Hz");
                    Registry::get().resetForTests();
                    MaskMapProcessor p;
                    p.setMode (mode, true);
                    juce::AudioProcessor::BusesLayout layout;
                    const auto set = channels == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo();
                    layout.inputBuses.add (set); layout.outputBuses.add (set);
                    expect (p.setBusesLayout (layout));
                    p.prepareToPlay (sr, 512);
                    expectEquals (p.getLatencySamples(), 0);
                    Signal sig (7);
                    juce::MidiBuffer midi;
                    bool same = true;
                    for (int bs : { 1, 17, 64, 256, 512, 333, 2048 })
                        for (int rep = 0; rep < 4; ++rep)
                        {
                            juce::AudioBuffer<float> buf (channels, bs), orig;
                            sig.fill (buf);
                            orig.makeCopyOf (buf);
                            p.processBlock (buf, midi);
                            same = same && identical (buf, orig);
                            if (rep == 1) SharedAnalysisThread::runPassNow();
                        }
                    expect (same, "output changed");
                }

        beginTest ("Switching modes during playback stays bit-identical");
        {
            Registry::get().resetForTests();
            MaskMapProcessor p;
            p.prepareToPlay (48000.0, 256);
            Signal sig (3);
            juce::MidiBuffer midi;
            bool same = true;
            for (int b = 0; b < 300; ++b)
            {
                if (b % 7 == 0) p.setMode (p.getMode() == Mode::Main ? Mode::Send : Mode::Main, true);
                juce::AudioBuffer<float> buf (2, 256), orig;
                sig.fill (buf); orig.makeCopyOf (buf);
                p.processBlock (buf, midi);
                same = same && identical (buf, orig);
                if (b % 3 == 0) SharedAnalysisThread::runPassNow();
            }
            expect (same);
        }
    }
};

//==============================================================================
class StateAndModeTests final : public juce::UnitTest
{
public:
    StateAndModeTests() : UnitTest ("State and modes", "MaskMap") {}

    void runTest() override
    {
        SharedAnalysisThread::setManualMode (true);

        beginTest ("New instances start in Send mode; only one DAW parameter");
        {
            Registry::get().resetForTests();
            MaskMapProcessor p;
            expect (p.getMode() == Mode::Send);
            expectEquals (p.getParameters().size(), 1);
            expectEquals (p.getParameters()[0]->getName (100), juce::String ("Fixes on/off"));
        }

        beginTest ("Mode, name, fixes, references and markers survive save/reload");
        {
            Session s;
            expect (s.loadReference (pinkNoise (11), 20.0));
            s.engine().addMarker ("Chorus");
            juce::MemoryBlock mainState;
            s.main->getStateInformation (mainState);

            MaskMapProcessor send;
            send.setManualTrackName ("Lead Vocal");
            FixSettings fx; fx.numBands = 1; fx.bands[0].type = (int) FixType::Bell; fx.bands[0].freq = 300; fx.bands[0].gainDb = -2.5f; fx.bands[0].q = 0.9f; fx.bands[0].setKey ("t2c");
            fx.volumeDb = -1.0f;
            send.getSendEngine().restoreFixes (fx);
            juce::MemoryBlock sendState;
            send.getStateInformation (sendState);
            expect (mainState.getSize() < 20000, "state should stay small");

            MaskMapProcessor restoredSend;
            restoredSend.setStateInformation (sendState.getData(), (int) sendState.getSize());
            expect (restoredSend.getMode() == Mode::Send);
            expectEquals (restoredSend.getTrackInfo().manualName, juce::String ("Lead Vocal"));
            expect (restoredSend.getSendEngine().getFixes() == fx);
            expectEquals (restoredSend.getSendEngine().getUuid(), send.getSendEngine().getUuid());

            s.main.reset();   // the old Main goes away
            MaskMapProcessor restoredMain;
            restoredMain.setStateInformation (mainState.getData(), (int) mainState.getSize());
            expect (restoredMain.getMode() == Mode::Main);
            auto* e = restoredMain.getMainEngine();
            expect (e != nullptr);
            if (e != nullptr)
            {
                e->forceResultsUpdate();
                auto r = e->getResults();
                expect (r->hasReference, "reference curve restored");
                expectEquals ((int) r->markers.size(), 1);
            }
        }

        beginTest ("One Main per session; removing the Main leaves Sends with their fixes");
        {
            Session s;
            auto& t = s.addTrack ("Piano", pinkNoise (1));
            s.run (0.5);
            expect (t.getSendEngine().getStatus() == SendEngine::Status::connected);

            MaskMapProcessor second;
            expect (second.anotherMainExists());
            expect (! second.setMode (Mode::Main, false), "second Main must be refused");
            expect (second.getMode() == Mode::Send);

            FixSettings fx; fx.volumeDb = -2.0f;
            t.getSendEngine().restoreFixes (fx);
            s.main.reset();
            SharedAnalysisThread::runPassNow();
            expect (t.getSendEngine().getStatus() == SendEngine::Status::noMain);
            expect (t.getSendEngine().getFixes() == fx);

            expect (second.setMode (Mode::Main, false), "now it can become Main");
        }
    }
};

//==============================================================================
class VerdictTests final : public juce::UnitTest
{
public:
    VerdictTests() : UnitTest ("Verdicts and clashes", "MaskMap") {}

    void runTest() override
    {
        beginTest ("+8 dB low shelf vs flat pink noise: 'way too low-heavy'");
        {
            Session s;
            expect (s.loadReference (pinkNoise (21), 20.0));
            auto mixSig = pinkNoise (22);
            mixSig->lowShelf (250.0f, 8.0f);
            // no Sends: feed the master directly through a single track that isn't a Send
            juce::AudioBuffer<float> buf (2, 512);
            juce::MidiBuffer midi;
            for (int i = 0; i < (int) (12.0 * 48000 / 512); ++i)
            {
                mixSig->fill (buf);
                s.main->processBlock (buf, midi);
                s.ph.time += 512 / 48000.0;
                if (i % 9 == 0) SharedAnalysisThread::runPassNow();
            }
            auto r = s.results();
            logMessage ("Low diff: " + juce::String (r->diff[Low], 2) + " dB\n" + allVerdicts (*r));
            expect (r->diff[Low] > 6.0f);
            const auto* v = findVerdict (*r, [] (const Verdict& x) { return x.summaryBand == Low; });
            expect (v != nullptr && v->text.contains ("way too low-heavy"));
            expect (findVerdict (*r, [] (const Verdict& x) { return x.isHint; }) != nullptr, "no-Sends hint shown");
        }

        beginTest ("Two Sends with overlapping band-limited noise: clash in the right band");
        {
            Session s;
            s.addTrack ("Synth A", bandNoise (31, 500, 1000));
            s.addTrack ("Synth B", bandNoise (32, 500, 1000));
            s.run (8.0);
            auto r = s.results();
            bool found = false;
            for (const auto& c : r->clashes)
                if (c.significant() && bandCentres()[(size_t) c.firstBand] <= 800.0f && bandCentres()[(size_t) c.lastBand] >= 630.0f) found = true;
            expect (found, "expected a clash around 500-1000 Hz");
        }

        beginTest ("Kick vs Bass at 60-90 Hz: verdict names both tracks");
        {
            Session s;
            auto kick = bandNoise (41, 60, 90);
            kick->gate = [] (double t) { return std::fmod (t, 0.5) < 0.2; };
            s.addTrack ("Kick", kick);
            s.addTrack ("Bass", bandNoise (42, 60, 90, -1.0f));
            s.run (8.0);
            auto r = s.results();
            logMessage (allVerdicts (*r));
            expect (findVerdict (*r, [] (const Verdict& v) { return v.isClash && v.text.contains ("Kick") && v.text.contains ("Bass"); }) != nullptr);
            // fix plan: duck the Bass under the Kick
            bool duck = false;
            for (const auto& p : r->plan) for (const auto& m : p.moves) duck = duck || (m.type == FixType::DynamicBell && r->tracks[(size_t) m.lane].name == "Bass");
            expect (duck, "plan should duck the Bass when the Kick hits");
        }

        beginTest ("Vocal masked by louder Chords: 'vocals buried by the Chords' verdict");
        {
            Session s;
            s.addTrack ("Vocal", bandNoise (51, 1000, 4000));
            s.addTrack ("Chords", bandNoise (52, 1000, 4000, 3.0f));
            s.run (8.0);
            auto r = s.results();
            logMessage (allVerdicts (*r));
            const auto* v = findVerdict (*r, [] (const Verdict& x) { return x.isClash && x.text.contains ("Vocal") && x.text.contains ("Chords"); });
            expect (v != nullptr);
            if (v != nullptr)
            {
                const auto& c = r->clashes[(size_t) v->clashIndex];
                expect (r->tracks[(size_t) c.laneA].name == "Vocal", "the Vocal is the one being covered");
                expect (v->text.contains ("buried") || v->text.contains ("covering") || v->text.contains ("fighting"));
                expect (bandCentres()[(size_t) c.firstBand] >= 800.0f, "clash range should be the vocal's range, not its faint edges");
            }
        }

        beginTest ("No Sends: frequency-only verdicts plus the Send-mode hint");
        {
            Session s;
            expect (s.loadReference (pinkNoise (61), 15.0));
            auto mix = pinkNoise (62);
            mix->filters.push_back ({ design::highShelf (48000, 6000, 0.7, -9), {} });
            juce::AudioBuffer<float> buf (2, 512);
            juce::MidiBuffer midi;
            for (int i = 0; i < 1100; ++i) { mix->fill (buf); s.main->processBlock (buf, midi); if (i % 9 == 0) SharedAnalysisThread::runPassNow(); }
            auto r = s.results();
            logMessage (allVerdicts (*r));
            expect (findVerdict (*r, [] (const Verdict& v) { return v.summaryBand == Air && ! v.isClash; }) != nullptr, "dull top end verdict");
            expect (findVerdict (*r, [] (const Verdict& v) { return v.isHint && v.text.contains ("Send mode"); }) != nullptr);
            expect (! r->canApply);
            expect (r->applyReason.contains ("Send mode"));
        }

        beginTest ("Silent tracks and a stopped transport skip analysis");
        {
            Session s;
            auto silent = pinkNoise (71); silent->gain = 0.0f;
            auto& quiet = s.addTrack ("Silent", silent);
            auto& loud = s.addTrack ("Loud", pinkNoise (72));
            s.run (3.0);
            expect (quiet.getSendEngine().framesSkippedSilent.load() > 0);
            expect (loud.getSendEngine().framesSkippedSilent.load() == 0);
            const auto sent = loud.getSendEngine().framesSent.load();
            const auto mainFrames = s.engine().framesAnalysed.load();
            s.ph.playing = false;
            s.run (3.0);
            expectEquals ((int) loud.getSendEngine().framesSent.load(), (int) sent);
            expectEquals ((int) s.engine().framesAnalysed.load(), (int) mainFrames);
        }
    }
};

//==============================================================================
class MatchingTests final : public juce::UnitTest
{
public:
    MatchingTests() : UnitTest ("Apply recommended fixes", "MaskMap") {}

    struct Watch
    {
        std::vector<FixSettings> last;
        float worstStep = 0, worstCut = 0, worstBoost = 0;
        int maxBands = 0;
        std::vector<std::vector<FixSettings>> perRound;
    };

    static void watch (Session& s, Watch& w)
    {
        w.last.assign (s.tracks.size(), FixSettings());
        s.afterPass = [&s, &w]
        {
            bool changed = false;
            std::vector<FixSettings> now;
            for (size_t i = 0; i < s.tracks.size(); ++i)
            {
                const auto f = s.tracks[i].removed ? FixSettings() : s.tracks[i].p->getSendEngine().getFixes();
                now.push_back (f);
                if (f != w.last[i])
                {
                    changed = true;
                    w.worstStep = std::max (w.worstStep, maxResponseStep (w.last[i], f));
                    w.maxBands = std::max (w.maxBands, (int) f.numBands);
                    for (int b = 0; b < f.numBands; ++b)
                    {
                        w.worstCut = std::min (w.worstCut, f.bands[b].gainDb);
                        w.worstBoost = std::max (w.worstBoost, f.bands[b].gainDb);
                    }
                }
            }
            if (changed) { w.perRound.push_back (now); w.last = now; }
        };
    }

    void runTest() override
    {
        beginTest ("Too much low end: reaches balanced in all 7 bands within 30 rounds, gradually");
        {
            Session s;
            expect (s.loadReference (pinkNoise (101), 20.0));
            auto bass = pinkNoise (102); bass->bandLimit (0, 300); bass->level (8.0f);
            auto keys = pinkNoise (103); keys->bandLimit (300, 4000);
            auto hats = pinkNoise (104); hats->bandLimit (4000, 0);
            s.addTrack ("Bass", bass);
            s.addTrack ("Keys", keys);
            s.addTrack ("Hats", hats);
            Watch w; watch (s, w);
            s.run (12.0);
            auto r0 = s.results();
            logMessage ("Start diffs: " + diffs (*r0) + "\n" + allVerdicts (*r0));
            expect (r0->canApply, r0->applyReason);
            const float startLow = r0->diff[Low];

            s.engine().startMatching (MatchKind::eq);
            for (int i = 0; i < 70 && s.results()->match.running; ++i) s.run (2.0);
            auto r = s.results();
            logMessage ("Rounds: " + juce::String (r->match.round) + "  end diffs: " + diffs (*r) + "\n" + r->match.stopMessage + "\n" + r->match.summary);
            for (size_t i = 0; i < s.tracks.size(); ++i)
                logMessage ("FIX " + s.tracks[i].name + ": " + s.tracks[i].p->getSendEngine().getFixes().describe().joinIntoString (" | "));
            logMessage ("LOG\n" + r->match.log.joinIntoString ("\n"));
            expect (! r->match.running);
            expect (r->match.round <= 30);
            int balanced = 0;
            for (auto d : r->match.nowDiff) if (std::abs (d) <= 1.5f) ++balanced;
            expectEquals (balanced, 7);
            expect (r->match.stopMessage.startsWith ("Done") || r->match.stopMessage.contains ("Tonally it matches"), r->match.stopMessage);
            expect (r->diff[Low] < startLow - 3.0f, "measured low end should come down too");
            expect (w.worstStep <= 0.52f, "max change per round " + juce::String (w.worstStep));
            expect (w.worstCut >= -6.01f && w.worstBoost <= 3.01f);
            expect (w.maxBands <= 8);
            expect (r->match.summary.contains ("Bass"), "summary mentions the Bass");

            beginTest ("Back one round restores exactly the previous round's settings");
            expect (w.perRound.size() >= 2);
            const auto prev = w.perRound[w.perRound.size() - 2];
            s.engine().backOneRound();
            s.run (0.3);
            for (size_t i = 0; i < s.tracks.size(); ++i)
                expect (s.tracks[i].p->getSendEngine().getFixes() == prev[i], "track " + juce::String ((int) i));

            beginTest ("Before/After compares by bypassing fixes, loudness-matched");
            s.engine().setCompareBefore (true);
            s.run (0.5);
            expect (Registry::get().compareBefore());
            expect (std::abs (Registry::get().compareGainDb()) < 12.0f);
            s.engine().setCompareBefore (false);

            beginTest ("Undo fixes returns every track to bit-identical pass-through");
            s.engine().undo (MatchKind::eq);
            s.run (2.5);
            bool same = true;
            s.onTrackBlock = [&same] (int, const juce::AudioBuffer<float>& in, const juce::AudioBuffer<float>& out) { same = same && identical (in, out); };
            s.run (1.0);
            s.onTrackBlock = nullptr;
            expect (same);
            expect (r->match.lastKind == MatchKind::eq);

            beginTest ("The Main's output is always identical to its input");
            juce::AudioBuffer<float> b (2, 512), orig; juce::MidiBuffer midi;
            Signal sig (5); sig.fill (b); orig.makeCopyOf (b);
            s.main->processBlock (b, midi);
            expect (identical (b, orig));
        }

        beginTest ("A problem shared by three tracks is corrected on all three, in proportion");
        {
            Session s;
            expect (s.loadReference (pinkNoise (201), 20.0));
            auto base = pinkNoise (202);
            // They take turns (never at the same time), so there's no clash: this
            // checks only how the tonal correction is shared out.
            auto pianoSig = bandNoise (203, 250, 500, 18.0f); pianoSig->gate = [] (double t) { return std::fmod (t, 3.0) < 1.0; };
            auto gtrSig = bandNoise (204, 250, 500, 16.0f);   gtrSig->gate = [] (double t) { const double x = std::fmod (t, 3.0); return x >= 1.0 && x < 2.0; };
            auto padSig = bandNoise (205, 250, 500, 13.0f);   padSig->gate = [] (double t) { return std::fmod (t, 3.0) >= 2.0; };
            s.addTrack ("Piano", pianoSig);
            s.addTrack ("Rhythm Gtr", gtrSig);
            s.addTrack ("Pad", padSig);
            s.addTrack ("Full", base);
            s.run (12.0);
            s.engine().startMatching (MatchKind::eq);
            s.run (13.0);
            s.engine().stopMatching();
            const auto piano = s.tracks[0].p->getSendEngine().getFixes();
            const auto gtr = s.tracks[1].p->getSendEngine().getFixes();
            const auto pad = s.tracks[2].p->getSendEngine().getFixes();
            // the tonal (share-based) trim for the Low-mid band, not the extra clash trims
            auto tonal = [] (const FixSettings& f) { float g = 0; for (int i = 0; i < f.numBands; ++i) if (f.bands[i].getKey().startsWith ("t2")) g += f.bands[i].gainDb; return g; };
            const float a = tonal (piano), b = tonal (gtr), c = tonal (pad);
            auto rr = s.results();
            logMessage ("Diffs: " + diffs (*rr) + "\n" + rr->match.log.joinIntoString ("\n") + "\n" + allVerdicts (*rr));
            logMessage ("Low-mid tonal trims: Piano " + juce::String (a, 2) + "  Gtr " + juce::String (b, 2) + "  Pad " + juce::String (c, 2));
            expect (a < -0.1f && b < -0.1f && c < -0.05f, "all three are trimmed");
            expect (a <= b && b <= c, "biggest contributor gets the biggest cut");
        }

        beginTest ("Matching pauses when the transport stops and continues on play");
        {
            Session s;
            expect (s.loadReference (pinkNoise (301), 15.0));
            auto bass = pinkNoise (302); bass->bandLimit (0, 300); bass->level (8.0f);
            s.addTrack ("Bass", bass);
            s.addTrack ("Keys", pinkNoise (303));
            s.run (10.0);
            s.engine().startMatching (MatchKind::eq);
            s.run (9.0);
            const int roundsBefore = s.results()->match.round;
            expect (roundsBefore >= 2);
            s.ph.playing = false;
            s.run (12.0);
            auto r = s.results();
            expectEquals (r->match.round, roundsBefore);
            expect (r->match.running);
            s.ph.playing = true;
            s.run (9.0);
            expect (s.results()->match.round > roundsBefore);
            s.engine().stopMatching();
            r = s.results();
            expect (! r->match.running);
            expect (r->match.stopMessage.startsWith ("Stopped"), r->match.stopMessage);
        }

        beginTest ("Impossible problems stop with a plain reason (limits / no improvement)");
        {
            Session s;
            expect (s.loadReference (pinkNoise (401), 15.0));
            auto bass = pinkNoise (402); bass->bandLimit (0, 200); bass->level (26.0f);   // far beyond -6 dB
            s.addTrack ("Bass", bass);
            auto keys = pinkNoise (403); keys->bandLimit (200, 0); keys->level (-6.0f);
            s.addTrack ("Keys", keys);
            s.run (10.0);
            s.engine().startMatching (MatchKind::eq);
            for (int i = 0; i < 70 && s.results()->match.running; ++i) s.run (2.0);
            auto r = s.results();
            logMessage (r->match.stopMessage);
            expect (! r->match.running);
            expect (r->match.stopMessage.startsWith ("Stopped"), r->match.stopMessage);
            expect (r->match.stopMessage.contains ("Bass"), "names the track that's still off");
            for (const auto& t : s.tracks)
            {
                const auto f = t.p->getSendEngine().getFixes();
                for (int b = 0; b < f.numBands; ++b) expect (f.bands[b].gainDb >= -6.01f && f.bands[b].gainDb <= 3.01f);
            }
        }
    }

    static juce::String diffs (const MainResults& r)
    {
        juce::String s;
        for (int i = 0; i < kNumSummary; ++i) s << summaryName (i) << " " << juce::String (r.diff[(size_t) i], 1) << "  ";
        return s;
    }
};

//==============================================================================
class DynamicAndSafetyTests final : public juce::UnitTest
{
public:
    DynamicAndSafetyTests() : UnitTest ("Dynamic EQ and safety", "MaskMap") {}

    void runTest() override
    {
        beginTest ("Dynamic EQ: the Bass is only cut while the Kick plays; removing the Kick frees it");
        {
            Session s (false);   // no Main: we act as the Main ourselves below
            auto kick = bandNoise (501, 60, 100, 6.0f);
            kick->gate = [] (double t) { return std::fmod (t, 1.0) < 0.3; };
            auto& kickP = s.addTrack ("Kick", kick);
            auto bassSig = std::make_shared<Signal> (502); bassSig->sineFreq = 80.0f; bassSig->gain = 0.1f;
            auto& bassP = s.addTrack ("Bass", bassSig);
            s.run (1.0);

            // Configure the duck the way the Main does
            auto& reg = Registry::get();
            const int kickSlot = kickP.getSendEngine().getSlot(), bassSlot = bassP.getSendEngine().getSlot();
            FixSettings fx; fx.numBands = 1;
            auto& b = fx.bands[0];
            b.type = (int) FixType::DynamicBell; b.freq = 80; b.q = 1.0f; b.gainDb = -6.0f; b.setKey ("d6");
            b.setTrigger (kickP.getSendEngine().getUuid()); b.triggerFreq = 80; b.thresholdDb = -45.0f;
            reg.mem().slots[kickSlot].triggerFreq[0].store (80.0f);
            reg.writeFixes (bassSlot, fx);
            s.run (2.0);

            double onSum = 0, offSum = 0; int onN = 0, offN = 0;
            s.onTrackBlock = [&] (int i, const juce::AudioBuffer<float>&, const juce::AudioBuffer<float>& out)
            {
                if (i != 1) return;
                const double rms = out.getRMSLevel (0, 0, out.getNumSamples());
                const double t = std::fmod (s.ph.time, 1.0);
                if (t > 0.08 && t < 0.28) { onSum += rms; ++onN; }
                else if (t > 0.7 && t < 0.98) { offSum += rms; ++offN; }
            };
            s.run (4.0);
            const float onDb = 20.0f * std::log10 ((float) (onSum / std::max (1, onN)) / 0.0707f);
            const float offDb = 20.0f * std::log10 ((float) (offSum / std::max (1, offN)) / 0.0707f);
            logMessage ("Bass while kick plays: " + juce::String (onDb, 2) + " dB, kick silent: " + juce::String (offDb, 2) + " dB");
            expect (onDb < -3.0f, "ducked while the kick plays");
            expect (std::abs (offDb) < 0.5f, "untouched while the kick is silent");

            s.removeTrack (0);
            s.run (2.0);
            onSum = offSum = 0; onN = offN = 0;
            s.run (3.0);
            const float afterDb = 20.0f * std::log10 ((float) ((onSum + offSum) / std::max (1, onN + offN)) / 0.0707f);
            logMessage ("Bass after the kick is removed: " + juce::String (afterDb, 2) + " dB");
            expect (std::abs (afterDb) < 0.7f, "returns to 0 dB when the kick disappears");
            s.onTrackBlock = nullptr;
        }

        beginTest ("Applying and undoing fixes during playback produces no clicks");
        {
            SharedAnalysisThread::setManualMode (true);
            Registry::get().resetForTests();
            MaskMapProcessor p;
            p.prepareToPlay (48000.0, 256);
            Signal sig (601); sig.sineFreq = 300.0f; sig.gain = 0.5f;
            juce::MidiBuffer midi;
            float worstJump = 0, last = 0;
            bool first = true;
            for (int b = 0; b < 1200; ++b)
            {
                if (b == 100)
                {
                    FixSettings fx; fx.numBands = 2;
                    fx.bands[0].type = (int) FixType::Bell; fx.bands[0].freq = 300; fx.bands[0].gainDb = -6; fx.bands[0].q = 0.9f; fx.bands[0].setKey ("a");
                    fx.bands[1].type = (int) FixType::LowShelf; fx.bands[1].freq = 120; fx.bands[1].gainDb = 3; fx.bands[1].q = 0.7f; fx.bands[1].setKey ("b");
                    fx.volumeDb = -3;
                    Registry::get().writeFixes (p.getSendEngine().getSlot(), fx);
                }
                if (b == 600) Registry::get().writeFixes (p.getSendEngine().getSlot(), FixSettings());
                if (b % 18 == 0) SharedAnalysisThread::runPassNow();
                juce::AudioBuffer<float> buf (2, 256);
                sig.fill (buf);
                p.processBlock (buf, midi);
                for (int i = 0; i < 256; ++i)
                {
                    const float y = buf.getSample (0, i);
                    if (! first) worstJump = std::max (worstJump, std::abs (y - last));
                    last = y; first = false;
                }
            }
            const float sineMaxStep = (float) (2 * kPi * 300.0 / 48000.0 * 0.5 * 1.6);
            logMessage ("Largest sample-to-sample jump: " + juce::String (worstJump, 4) + " (allowed " + juce::String (sineMaxStep, 4) + ")");
            expect (worstJump < sineMaxStep);
        }
    }
};

//==============================================================================
class BalanceVolumeTests final : public juce::UnitTest
{
public:
    BalanceVolumeTests() : UnitTest ("Balance volumes", "MaskMap") {}

    void runTest() override
    {
        beginTest ("A Bass that's 6 dB too loud gets turned down about 6 dB; no EQ is used");
        Session s;
        expect (s.loadReference (pinkNoise (701), 20.0));
        auto bass = pinkNoise (702); bass->bandLimit (0, 250); bass->level (6.0f);
        s.addTrack ("Bass", bass);
        auto keys = pinkNoise (703); keys->bandLimit (250, 4000);
        auto hats = pinkNoise (704); hats->bandLimit (4000, 0);
        auto vox = pinkNoise (705); vox->bandLimit (1000, 4000); vox->level (-12.0f);
        s.addTrack ("Keys", keys);
        s.addTrack ("Hats", hats);
        s.addTrack ("Lead Vocal", vox);
        s.run (12.0);
        auto r0 = s.results();
        expect (r0->canBalance, r0->balanceReason);
        float worstStep = 0;
        std::vector<float> last (4, 0.0f);
        s.afterPass = [&]
        {
            for (int i = 0; i < 4; ++i)
            {
                const float v = s.tracks[(size_t) i].p->getSendEngine().getFixes().volumeDb;
                worstStep = std::max (worstStep, std::abs (v - last[(size_t) i]));
                last[(size_t) i] = v;
            }
        };
        s.engine().startMatching (MatchKind::volume);
        for (int i = 0; i < 70 && s.results()->match.running; ++i) s.run (2.0);
        auto r = s.results();
        const auto bassFx = s.tracks[0].p->getSendEngine().getFixes();
        logMessage ("Rounds " + juce::String (r->match.round) + ", Bass volume " + juce::String (bassFx.volumeDb, 2) + " dB, vocal "
                    + juce::String (s.tracks[3].p->getSendEngine().getFixes().volumeDb, 2) + " dB\n" + r->match.stopMessage + "\n" + r->match.summary);
        expect (! r->match.running);
        expect (bassFx.volumeDb < -4.5f && bassFx.volumeDb >= -6.01f, "Bass turned down about 6 dB");
        expect (bassFx.numBands == 0, "no EQ bands");
        expect (worstStep <= 0.501f, "no more than 0.5 dB per round");
        expect (std::abs (s.tracks[3].p->getSendEngine().getFixes().volumeDb) <= 1.501f, "the vocal only moves a little");

        beginTest ("Undo volumes returns every track to bit-identical");
        s.afterPass = nullptr;
        s.engine().undo (MatchKind::volume);
        s.run (2.5);
        bool same = true;
        s.onTrackBlock = [&same] (int, const juce::AudioBuffer<float>& in, const juce::AudioBuffer<float>& out) { same = same && identical (in, out); };
        s.run (1.0);
        s.onTrackBlock = nullptr;
        expect (same);
    }
};

//==============================================================================
class PerformanceTests final : public juce::UnitTest
{
public:
    PerformanceTests() : UnitTest ("Performance", "MaskMap") {}

    static double cpuOfRun (Session& s, double seconds)
    {
        s.maskmapMs = 0;
        s.run (seconds);
        return s.maskmapMs / (seconds * 1000.0) * 100.0;   // % of one core, MaskMap's own work only
    }

    void runTest() override
    {
        beginTest ("Load test: 40 Sends + 1 Main at 48 kHz, 256-sample buffers");
        {
            Session s (true, 256);
            s.engine().setEco (true);
            for (int i = 0; i < 40; ++i)
            {
                auto sig = pinkNoise (900 + i);
                sig->bandLimit (40.0f * (float) (1 + i % 8), 2000.0f * (float) (1 + i % 5));
                s.addTrack ("Track " + juce::String (i + 1), sig);
            }
            s.run (2.0);   // warm up
            const double playing = cpuOfRun (s, 10.0);
            s.ph.playing = false;
            const double stopped = cpuOfRun (s, 10.0);
            logMessage ("MaskMap CPU (40 Sends + Main): playing " + juce::String (playing, 2)
                        + "% of one core, stopped " + juce::String (stopped, 2) + "%");
            const auto r = s.results();
            expectEquals (r->numAliveTracks, 40);
            // shared CI machines are slower and noisier than a real PC: be lenient there
            const bool ci = juce::SystemStats::getEnvironmentVariable ("CI", {}).isNotEmpty();
            expect (playing < (ci ? 25.0 : 10.0), "under about 10% of one core while playing");
            expect (stopped < 1.5, "close to 0% with the transport stopped");
            expectEquals ((int) MaskMapProcessor::repaintCount.load(), 0, "no drawing with all windows closed");
        }

        beginTest ("Eco mode: results match closely, and it does less work");
        {
            auto runWith = [] (bool eco, int64_t& framesOut, MainResults& out)
            {
                Session s;
                s.engine().setEco (eco);
                if (! s.loadReference (pinkNoise (950), 10.0)) std::cout << "reference failed\n";
                auto piano = pinkNoise (951); piano->bandLimit (100, 3000);
                auto& p = s.addTrack ("Piano", piano);
                s.addTrack ("Hats", bandNoise (952, 5000, 15000));
                s.run (12.0);
                framesOut = p.getSendEngine().framesSent.load();
                out = *s.results();
                std::cout << "eco=" << eco << " ref=" << out.hasReference << " mix=" << out.mixValid << " diffLow=" << out.diff[Low] << "\n";
            };
            int64_t ecoFrames = 0, fullFrames = 0;
            MainResults ecoR, fullR;
            runWith (true, ecoFrames, ecoR);
            runWith (false, fullFrames, fullR);
            float worst = 0;
            for (int i = 0; i < kNumSummary; ++i) worst = std::max (worst, std::abs (ecoR.diff[(size_t) i] - fullR.diff[(size_t) i]));
            logMessage ("Send frames: eco " + juce::String ((int) ecoFrames) + ", full " + juce::String ((int) fullFrames) + "; biggest band difference " + juce::String (worst, 2) + " dB");
            expect (ecoFrames < fullFrames * 0.7, "eco analyses fewer frames");
            expect (worst < 1.0f, "results match closely");
        }
    }
};

//==============================================================================
class WindowTests final : public juce::UnitTest
{
public:
    WindowTests() : UnitTest ("Windows", "MaskMap") {}

    static void snapshot (juce::Component& c, const char* name)
    {
        auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 1.5f);
        const auto dir = juce::SystemStats::getEnvironmentVariable ("MASKMAP_SNAPSHOT_DIR", {});
        if (dir.isEmpty()) return;
        auto f = juce::File (dir).getChildFile (name);
        f.deleteFile();
        juce::FileOutputStream out (f);
        juce::PNGImageFormat().writeImageToStream (img, out);
    }

    void runTest() override
    {
        beginTest ("Window resizes with the mode; Main window shows real data");
        Session s;
        expect (s.loadReference (pinkNoise (1001), 15.0));
        auto bass = pinkNoise (1002); bass->bandLimit (0, 300); bass->level (7.0f);
        auto kick = bandNoise (1003, 50, 100, 4.0f); kick->gate = [] (double t) { return std::fmod (t, 0.5) < 0.15; };
        auto piano = pinkNoise (1004); piano->bandLimit (200, 3000);
        auto vox = bandNoise (1005, 1000, 4000, -2.0f);
        auto gtr = bandNoise (1006, 1000, 4000, 1.0f);
        s.addTrack ("Bass", bass);
        s.addTrack ("Kick", kick);
        s.addTrack ("Piano", piano);
        s.addTrack ("Lead Vocal", vox);
        s.addTrack ("Rhythm Gtr", gtr);
        s.engine().addMarker ("Verse");
        s.run (20.0);
        s.ph.time = 20.0;
        s.engine().addMarker ("Chorus");
        s.run (10.0);
        s.engine().startMatching (MatchKind::eq);
        s.run (18.0);

        auto& sendP = *s.tracks[0].p;
        std::unique_ptr<juce::AudioProcessorEditor> sendEd (sendP.createEditor());
        const auto sendBounds = sendEd->getBounds();
        snapshot (*sendEd, "send.png");

        std::unique_ptr<juce::AudioProcessorEditor> mainEd (s.main->createEditor());
        expect (mainEd->getWidth() > sendBounds.getWidth());
        auto* me = dynamic_cast<MaskMapEditor*> (mainEd.get());
        expect (me != nullptr);
        s.engine().forceResultsUpdate();
        // drive the editor's refresh by hand (its timer only runs when on screen)
        mainEd->setSize (1400, 860);
        if (me != nullptr)
        {
            me->refreshNow();
            snapshot (*mainEd, "main_reference.png");
            me->getMainView().showTab (1);
            me->refreshNow();
            snapshot (*mainEd, "main_maskmap.png");
            me->getMainView().showTab (0);
        }
        s.engine().stopMatching();
        s.engine().forceResultsUpdate();
        mainEd.reset();
        sendEd.reset();
        expect (MaskMapProcessor::repaintCount.load() > 0, "windows draw when open");
    }
};

static CoreTests coreTests;
static PassThroughTests passThroughTests;
static StateAndModeTests stateTests;
static VerdictTests verdictTests;
static MatchingTests matchingTests;
static DynamicAndSafetyTests dynamicTests;
static BalanceVolumeTests balanceTests;
static PerformanceTests performanceTests;
static WindowTests windowTests;

//==============================================================================
int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    SharedAnalysisThread::setManualMode (true);

    juce::UnitTestRunner runner;
    runner.setAssertOnFailure (false);
    if (argc > 1) runner.runTestsInCategory (argv[1]);
    else runner.runTestsInCategory ("MaskMap");

    int failures = 0;
    for (int i = 0; i < runner.getNumResults(); ++i)
        failures += runner.getResult (i)->failures;
    std::cout << (failures == 0 ? "\nALL TESTS PASSED\n" : "\nSOME TESTS FAILED\n");
    return failures == 0 ? 0 : 1;
}
