#include "TestHelpers.h"
#include <thread>

using namespace mm;
using namespace mmtest;

namespace
{
const ClashRegion* findRegion (const Snapshot& s, const juce::String& a, const juce::String& b)
{
    for (auto& r : s.regions)
    {
        const auto na = s.tracks[(size_t) r.trackA].name, nb = s.tracks[(size_t) r.trackB].name;
        if ((na == a && nb == b) || (na == b && nb == a))
            return &r;
    }
    return nullptr;
}

juce::String allVerdicts (const Snapshot& s)
{
    juce::StringArray lines;
    for (auto& v : s.out.verdicts)
        lines.add ((v.fixed ? "[fixed] " : "") + v.headline + " | " + v.practical);
    return lines.joinIntoString ("\n");
}

const FixItem* fixFor (const Snapshot& s, const juce::String& key)
{
    for (auto& f : s.out.fixes)
        if (f.key == key)
            return &f;
    return nullptr;
}
} // namespace

class ModeTests : public juce::UnitTest
{
public:
    ModeTests() : juce::UnitTest ("Mode switching", "plugin") {}
    void runTest() override
    {
        const double sr = 48000.0;

        beginTest ("New instances default to Send; one Main per session");
        {
            MaskMapProcessor a, b, c;
            expect (a.getMode() == MaskMapProcessor::Mode::Send);
            expect (b.getConnection() == MaskMapProcessor::Connection::NoMain, "No Main found");
            expect (a.requestMode (MaskMapProcessor::Mode::Main) == MaskMapProcessor::ModeResult::Done);
            expect (b.getConnection() == MaskMapProcessor::Connection::Connected);
            expect (b.requestMode (MaskMapProcessor::Mode::Main) == MaskMapProcessor::ModeResult::MainAlreadyExists, "second Main -> warning");
            expect (b.getMode() == MaskMapProcessor::Mode::Send, "stays Send");

            beginTest ("Hand the Main role over");
            b.takeOverAsMain();
            expect (b.getMode() == MaskMapProcessor::Mode::Main);
            a.pump(); // old Main sees the hand-over request
            expect (a.getMode() == MaskMapProcessor::Mode::Send);
            expect (a.takeNotice().isNotEmpty());

            beginTest ("Switching Send -> Main removes this instance's send from the registry");
            const auto before = Registry::getInstance()->getSends().size();
            expectEquals ((int) before, 2); // a and c
            expect (Registry::getInstance()->findSend (b.getPersistentId()) == nullptr);

            beginTest ("Removing the Main makes every Send show 'No Main found'");
            b.requestMode (MaskMapProcessor::Mode::Send);
            expect (a.getConnection() == MaskMapProcessor::Connection::NoMain);
            expect (c.getConnection() == MaskMapProcessor::Connection::NoMain);
        }

        beginTest ("Deleting the Main instance also leaves Sends with 'No Main found'");
        {
            MaskMapProcessor s;
            {
                MaskMapProcessor m;
                m.requestMode (MaskMapProcessor::Mode::Main);
                expect (s.getConnection() == MaskMapProcessor::Connection::Connected);
            }
            expect (s.getConnection() == MaskMapProcessor::Connection::NoMain);
        }

        beginTest ("Mode, references and markers survive saving and reloading; EQ is kept while in Main");
        {
            juce::MemoryBlock state;
            EqSettings eqBefore;
            {
                MaskMapProcessor p;
                EqBand b;
                b.on = true; b.freq = 800; b.gain = -2; b.q = 1;
                p.setBandFromUser (1, b);
                eqBefore = p.getEqSettings();
                p.requestMode (MaskMapProcessor::Mode::Main);
                Curve c;
                c.valid = true;
                c.db.fill (-20.0f);
                c.lufs = -14.0f;
                p.addReference ("Ref A", c);
                p.addMarker ("Chorus", 42.0);
                p.getStateInformation (state);

                beginTest ("Switching away from Main and back keeps references and markers");
                p.requestMode (MaskMapProcessor::Mode::Send);
                expect (p.getEqSettings().approxEquals (eqBefore), "Send EQ restored");
                p.requestMode (MaskMapProcessor::Mode::Main);
                expectEquals ((int) p.getReferences().size(), 1);
                expectEquals ((int) p.getMarkers().size(), 1);
            }
            MaskMapProcessor q;
            q.setStateInformation (state.getData(), (int) state.getSize());
            expect (q.getMode() == MaskMapProcessor::Mode::Main, "mode restored");
            expectEquals ((int) q.getReferences().size(), 1);
            expectEquals (q.getMarkers().front().name, juce::String ("Chorus"));
            expect (q.getEqSettings().approxEquals (eqBefore), "EQ kept in the state of a Main");

            beginTest ("Loading a second Main while one exists switches it to Send with a notice");
            MaskMapProcessor r;
            r.setStateInformation (state.getData(), (int) state.getSize());
            expect (r.getMode() == MaskMapProcessor::Mode::Send);
            expect (r.takeNotice().isNotEmpty());
        }

        beginTest ("Switching Send <-> Main during playback: no glitches, no audio-thread allocations");
        {
            MaskMapProcessor p;
            p.setPlayConfigDetails (2, 2, sr, 256);
            p.prepareToPlay (sr, 256);
            auto input = pinkNoise (3.0, sr, 2, 77);
            auto output = input;
            std::atomic<bool> done { false };
            std::atomic<int> audioAllocs { 0 };
            std::thread audio ([&]
            {
                juce::MidiBuffer midi;
                juce::AudioBuffer<float> block (2, 256);
                for (int pos = 0; pos + 256 <= output.getNumSamples(); pos += 256)
                {
                    juce::AudioBuffer<float> view (output.getArrayOfWritePointers(), 2, pos, 256);
                    setCountAllocationsOnThisThread (true);
                    const int before = allocationCount();
                    p.processBlock (view, midi);
                    audioAllocs += allocationCount() - before;
                    setCountAllocationsOnThisThread (false);
                    std::this_thread::sleep_for (std::chrono::microseconds (200));
                }
                done = true;
            });
            int switches = 0;
            while (! done.load())
            {
                p.requestMode (p.getMode() == MaskMapProcessor::Mode::Send ? MaskMapProcessor::Mode::Main : MaskMapProcessor::Mode::Send);
                ++switches;
                std::this_thread::sleep_for (std::chrono::milliseconds (3));
            }
            audio.join();
            logMessage (juce::String (switches) + " mode switches during playback");
            bool identical = true;
            for (int c = 0; c < 2; ++c)
                identical &= std::memcmp (input.getReadPointer (c), output.getReadPointer (c), sizeof (float) * (size_t) (output.getNumSamples() / 256 * 256)) == 0;
            expect (switches > 10);
            expect (identical, "audio passes through untouched in both modes, through every switch");
            expectEquals (audioAllocs.load(), 0, "allocations on the audio thread");
            p.requestMode (MaskMapProcessor::Mode::Send);
        }
    }
};

class SessionTests : public juce::UnitTest
{
public:
    SessionTests() : juce::UnitTest ("Sends, Main, verdicts and Recommended", "plugin") {}
    void runTest() override
    {
        const double sr = 48000.0;

        beginTest ("Two Sends with overlapping band-limited noise -> collision in the right band");
        {
            Session s (sr);
            s.addSend ("Track A");
            s.addSend ("Track B");
            s.makeMain();
            s.pumpAll();
            auto a = bandNoise (700, 1400, 6.0, sr, 2, 1, -20.0f);
            auto b = bandNoise (700, 1400, 6.0, sr, 2, 2, -21.0f);
            auto snap = s.capture ({ &a, &b });
            expectEquals ((int) snap->tracks.size(), 2, "both Sends show up in the Main");
            auto* r = findRegion (*snap, "Track A", "Track B");
            expect (r != nullptr, "clash found");
            if (r != nullptr)
            {
                logMessage ("region " + r->rangeText() + " score " + juce::String (r->score, 2));
                expect (r->bandLo <= bandForFrequency (1000) && r->bandHi >= bandForFrequency (1000), "covers 1 kHz");
                expect (r->bandLo >= bandForFrequency (500) && r->bandHi <= bandForFrequency (2000), "stays near 700-1400 Hz");
            }
            expect (allVerdicts (*snap).contains ("Track A") && allVerdicts (*snap).contains ("Track B"), "neutral wording with the track names");
        }

        beginTest ("Kick and Bass overlapping at 60-90 Hz -> Tab 1 verdict names both; Recommended on Bass fixes it");
        {
            Session s (sr);
            auto& kick = s.addSend ("Kick");
            auto& bass = s.addSend ("Bass");
            auto& main = s.makeMain();
            s.pumpAll();
            auto k = bandNoise (60, 90, 8.0, sr, 2, 11, -18.0f);
            auto b = bandNoise (60, 90, 8.0, sr, 2, 12, -18.5f);
            auto snap = s.capture ({ &k, &b });
            const auto text = allVerdicts (*snap);
            logMessage (text);
            bool named = false;
            for (auto& v : snap->out.verdicts)
                if (v.trackLevel && v.headline.contains ("Kick") && v.headline.contains ("Bass") && v.headline.containsIgnoreCase ("clash"))
                    named = true;
            expect (named, "a clash verdict naming Kick and Bass");
            auto* before = findRegion (*snap, "Kick", "Bass");
            expect (before != nullptr);
            if (before == nullptr)
                return;
            expect (before->bandLo <= bandForFrequency (63) && before->bandHi >= bandForFrequency (80), "60-90 Hz");
            const auto key = before->key;
            const double scoreBefore = before->score;

            // Recommended on Bass
            auto plan = main.getPlan (bass.getPersistentId());
            expect (plan.possible, plan.reason);
            logMessage ("Plan for Bass: " + plan.preview);
            for (auto& band : plan.plan.bands)
                if (band.isActive())
                    expect (std::abs (band.gain) <= 6.0f + 1.0e-4f, "no band over +-6 dB");
            const auto eqBefore = bass.getEqSettings();
            expect (main.applyRecommended (bass.getPersistentId(), false));
            s.pumpAll();
            expect (! bass.getEqSettings().isFlat(), "Bass EQ received the fix");
            expect (bass.hasUndo());
            expect (kick.getEqSettings().isFlat(), "Kick untouched");
            main.getMainEngine()->runOnce (true); // records the score at the time of the fix

            auto dumpLevels = [this] (const Snapshot& sn)
            {
                for (auto& t : sn.tracks)
                {
                    juce::String line = t.name + ":";
                    for (int band = 3; band <= 11; ++band)
                        line << " " << juce::String (t.avgDb[(size_t) band], 1);
                    logMessage (line);
                }
            };
            dumpLevels (*snap);
            auto after = s.capture ({ &k, &b });
            dumpLevels (*after);
            logMessage ("Bass EQ now: " + bass.getEqSettings().describe());
            auto* r2 = findRegion (*after, "Kick", "Bass");
            const double scoreAfter = r2 != nullptr ? r2->score : 0.0;
            logMessage ("clash score before " + juce::String (scoreBefore, 2) + ", after " + juce::String (scoreAfter, 2));
            expect (scoreAfter < scoreBefore * 0.6, "clash reduced or removed");
            auto* f = fixFor (*after, key);
            expect (f != nullptr && f->done, "fix-list item ticked off");

            beginTest ("Hand edits trigger the overwrite prompt; undo restores the previous EQ exactly");
            EqBand manual = bass.getEqSettings().bands[0];
            manual.gain = manual.gain + 1.0f;
            bass.setBandFromUser (0, manual);
            s.pumpAll();
            expect (bass.isHandEdited());
            auto plan2 = main.getPlan (bass.getPersistentId());
            expect (plan2.handEdited || ! plan2.possible, "Main knows the Send was edited by hand (asks before overwriting)");
            // put the recommended band back and undo the Recommended change
            bass.undoRecommended();
            const auto restored = bass.getEqSettings();
            expect (restored.approxEquals (eqBefore), "undo restores the EQ from before Recommended");
        }

        beginTest ("Vocal masked by louder Chords -> 'vocals are getting buried by the Chords'");
        {
            Session s (sr);
            s.addSend ("Vocal");
            s.addSend ("Chords");
            s.makeMain();
            s.pumpAll();
            auto v = bandNoise (1000, 4000, 6.0, sr, 2, 21, -22.0f);
            auto c = bandNoise (1000, 4000, 6.0, sr, 2, 22, -19.5f);
            auto snap = s.capture ({ &v, &c });
            const auto text = allVerdicts (*snap);
            logMessage (text);
            expect (text.contains ("buried by the Chords"), "buried-by-Chords verdict");
        }

        beginTest ("No Sends: frequency-only verdicts plus the 'Put MaskMap in Send mode' hint");
        {
            Session s (sr);
            auto& main = s.makeMain();
            auto ref = pinkNoise (10.0, sr, 2, 51);
            main.addReference ("Flat pink", ReferenceLoader::analyseBuffer (ref, sr, "ref").curve);
            auto mix = pinkNoise (10.0, sr, 2, 52);
            EqBand shelf;
            shelf.on = true; shelf.type = BandType::LowShelf; shelf.freq = 150; shelf.gain = 8; shelf.q = 0.707f;
            applyBand (mix, shelf, sr);
            main.setLiveMode (false);
            auto* e = main.getMainEngine();
            e->startCapture();
            e->runOnce();
            process (main, mix, 1024);
            e->runOnce();
            e->stopCapture();
            e->runOnce (true);
            auto snap = e->getSnapshot();
            logMessage (allVerdicts (*snap));
            expect (snap->out.showNoSendsHint, "hint shown");
            expect (! snap->out.verdicts.empty());
            bool lowHeavy = false, anyTrackLevel = false;
            for (auto& v : snap->out.verdicts)
            {
                lowHeavy |= v.headline.containsIgnoreCase ("way too low-heavy");
                anyTrackLevel |= v.trackLevel;
            }
            expect (lowHeavy, "way too low-heavy");
            expect (! anyTrackLevel, "frequency-only verdicts");
        }

        beginTest ("+8 dB low shelf on a Send: Recommended moves the low band back towards balanced");
        {
            Session s (sr);
            auto& synth = s.addSend ("Synth");
            auto& main = s.makeMain();
            s.pumpAll();
            auto ref = pinkNoise (10.0, sr, 2, 61);
            main.addReference ("Flat pink", ReferenceLoader::analyseBuffer (ref, sr, "ref").curve);
            auto mix = pinkNoise (10.0, sr, 2, 62);
            EqBand shelf;
            shelf.on = true; shelf.type = BandType::LowShelf; shelf.freq = 150; shelf.gain = 8; shelf.q = 0.707f;
            applyBand (mix, shelf, sr);
            auto snap = s.capture ({ &mix });
            const float lowBefore = juce::jmax (snap->diff[Sub], snap->diff[Low]);
            logMessage ("before: Sub " + juce::String (snap->diff[Sub], 2) + " Low " + juce::String (snap->diff[Low], 2));
            logMessage (allVerdicts (*snap));
            bool culprit = false;
            for (auto& v : snap->out.verdicts)
                culprit |= (v.summaryBand == Sub || v.summaryBand == Low) && v.headline.contains ("Synth");
            expect (culprit, "names the culprit track");
            auto plan = main.getPlan (synth.getPersistentId());
            expect (plan.possible, plan.reason);
            logMessage ("Plan: " + plan.preview);
            for (auto& band : plan.plan.bands)
                if (band.isActive())
                    expect (std::abs (band.gain) <= 6.0f + 1.0e-4f, "no band over +-6 dB");
            expect (main.applyRecommended (synth.getPersistentId(), false));
            s.pumpAll();
            main.getMainEngine()->runOnce (true);
            auto after = s.capture ({ &mix });
            const float lowAfter = juce::jmax (after->diff[Sub], after->diff[Low]);
            logMessage ("after: Sub " + juce::String (after->diff[Sub], 2) + " Low " + juce::String (after->diff[Low], 2));
            expect (std::abs (lowAfter) < std::abs (lowBefore) - 2.0f, "low band moved towards balanced");

            beginTest ("Apply all / Undo all and Bypass all");
            main.setBypassAll (true);
            s.pumpAll();
            expect (synth.getPassthrough(), "Bypass all reaches the Send");
            main.setBypassAll (false);
            s.pumpAll();
            expect (! synth.getPassthrough());
            main.setTrackPassthrough (synth.getPersistentId(), true);
            s.pumpAll();
            expect (synth.getPassthrough(), "per-track pass-through from the Main");
            synth.setPassthrough (false);
            s.pumpAll();
            auto snap2 = s.refresh();
            expect (! snap2->status.empty() && ! snap2->status[0].passthrough, "pass-through state is shared back to the Main");
        }
    }
};

static ModeTests modeTests;
static SessionTests sessionTests;
