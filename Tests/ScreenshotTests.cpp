#include "TestHelpers.h"
#include "Plugin/PluginEditor.h"
#include "UI/MainView.h"

using namespace mm;
using namespace mmtest;

/** Renders the editor in each mode to PNGs (only when MASKMAP_SCREENSHOT_DIR is set). */
class ScreenshotTests : public juce::UnitTest
{
public:
    ScreenshotTests() : juce::UnitTest ("UI screenshots", "screenshots") {}

    static void save (juce::Component& c, const juce::File& f)
    {
        auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f);
        f.deleteFile();
        juce::FileOutputStream os (f);
        juce::PNGImageFormat().writeImageToStream (img, os);
    }

    static void settle (Session& s, int rounds = 6)
    {
        for (int i = 0; i < rounds; ++i)
        {
            s.pumpAll();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (60);
        }
    }

    void runTest() override
    {
        const auto dirPath = juce::SystemStats::getEnvironmentVariable ("MASKMAP_SCREENSHOT_DIR", {});
        beginTest ("Render editor");
        if (dirPath.isEmpty())
        {
            expect (true);
            return;
        }
        juce::File dir (dirPath);
        dir.createDirectory();
        const double sr = 48000.0;

        Session s (sr);
        auto& kick = s.addSend ("Kick");
        s.addSend ("Bass");
        s.addSend ("Vocal");
        s.addSend ("Piano");
        auto& main = s.makeMain();
        s.pumpAll();
        auto ref = pinkNoise (8.0, sr, 2, 1);
        main.addReference ("Reference Song", ReferenceLoader::analyseBuffer (ref, sr, "ref").curve);
        main.addMarker ("Verse", 0.0);
        main.addMarker ("Chorus", 6.0);

        auto k = bandNoise (50, 100, 12.0, sr, 2, 2, -16.0f);
        auto b = bandNoise (55, 120, 12.0, sr, 2, 3, -17.0f);
        auto v = bandNoise (900, 4000, 12.0, sr, 2, 4, -24.0f);
        auto p = bandNoise (200, 3000, 12.0, sr, 2, 5, -20.0f);
        for (int c = 0; c < 2; ++c)
            p.applyGain (c, 0, (int) (6 * sr), 0.3f); // piano quieter in the verse
        auto snap = s.capture ({ &k, &b, &v, &p });
        expect (! snap->tracks.empty());

        {
            std::unique_ptr<juce::AudioProcessorEditor> ed (main.createEditor());
            ed->setSize (1320, 840);
            settle (s);
            save (*ed, dir.getChildFile ("main_reference_check.png"));
            for (int i = 0; i < ed->getNumChildComponents(); ++i)
                if (auto* view = dynamic_cast<ui::MainView*> (ed->getChildComponent (i)))
                    view->showTab (1);
            settle (s);
            save (*ed, dir.getChildFile ("main_maskmap.png"));
        }

        // apply Recommended to Bass and show the Send's EQ screen
        main.applyRecommended (s.sends[1]->getPersistentId(), false);
        settle (s);
        {
            std::unique_ptr<juce::AudioProcessorEditor> ed (s.sends[1]->createEditor());
            ed->setSize (860, 600);
            s.play ({ &k, &b, &v, &p });
            settle (s);
            save (*ed, dir.getChildFile ("send_eq.png"));
        }
        juce::ignoreUnused (kick);
    }
};

static ScreenshotTests screenshotTests;

/** CPU benchmark (category "bench"): % of one core per instance, relative to real time. */
class BenchTests : public juce::UnitTest
{
public:
    BenchTests() : juce::UnitTest ("CPU benchmark", "bench") {}

    static double percentOfRealtime (MaskMapProcessor& p, juce::AudioBuffer<float>& audio, double sr)
    {
        const auto t0 = juce::Time::getHighResolutionTicks();
        process (p, audio, 512);
        const auto secs = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0);
        return 100.0 * secs / (audio.getNumSamples() / sr);
    }

    void runTest() override
    {
        beginTest ("Per-instance cost at 48 kHz, 512-sample blocks");
        const double sr = 48000.0;
        auto audio = pinkNoise (60.0, sr, 2, 9);
        {
            MaskMapProcessor idle;
            idle.setPlayConfigDetails (2, 2, sr, 512);
            idle.prepareToPlay (sr, 512);
            auto a = audio;
            logMessage ("Send, EQ flat, no Main:   " + juce::String (percentOfRealtime (idle, a, sr), 3) + " % of one core");
        }
        Session s (sr);
        auto& send = s.addSend ("Synth");
        auto& main = s.makeMain();
        s.pumpAll();
        auto* engine = main.getMainEngine();
        engine->runOnce (true);

        // feed 1 s at a time, draining exactly like the background threads do, and time each part
        auto run = [&] (const juce::String& label)
        {
            double sendAudio = 0, mainAudio = 0, worker = 0, analysis = 0;
            auto a = audio;
            for (int pos = 0; pos < a.getNumSamples(); pos += 48000)
            {
                juce::AudioBuffer<float> view (a.getArrayOfWritePointers(), 2, pos, juce::jmin (48000, a.getNumSamples() - pos));
                auto t = juce::Time::getHighResolutionTicks();
                process (send, view, 512);
                sendAudio += juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t);
                t = juce::Time::getHighResolutionTicks();
                process (main, view, 512);
                mainAudio += juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t);
                t = juce::Time::getHighResolutionTicks();
                Registry::getInstance()->runWorkerOnce();
                worker += juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t);
                t = juce::Time::getHighResolutionTicks();
                engine->runOnce (false);
                analysis += juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t);
            }
            const double len = a.getNumSamples() / sr;
            logMessage (label + ": Send audio thread " + juce::String (100.0 * sendAudio / len, 3) + " %, Send analysis (registry worker) "
                        + juce::String (100.0 * worker / len, 3) + " %, Main audio thread " + juce::String (100.0 * mainAudio / len, 3)
                        + " %, Main analysis thread " + juce::String (100.0 * analysis / len, 3) + " %");
        };
        run ("EQ flat");
        EqSettings eq;
        eq.bands[0] = { true, BandType::Bell, 300.0f, -3.0f, 0.8f };
        eq.bands[1] = { true, BandType::DynamicBell, 3000.0f, -4.0f, 1.5f, -40.0f };
        eq.bands[2] = { true, BandType::LowShelf, 120.0f, -2.0f, 0.7f };
        eq.bands[3] = { true, BandType::HighCut, 16000.0f, 0.0f, 0.7f };
        for (int i = 0; i < 4; ++i)
            send.setBandFromUser (i, eq.bands[(size_t) i]);
        s.pumpAll();
        run ("4 EQ bands");
        const auto t1 = juce::Time::getHighResolutionTicks();
        for (int i = 0; i < 40; ++i)
            engine->runOnce (true);
        const auto snapSecs = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t1) / 40.0;
        logMessage ("Main snapshot/verdicts (4 per second, live window, 1 Send): " + juce::String (100.0 * snapSecs * 4.0, 3) + " %");
        expect (true);
    }
};

static BenchTests benchTests;
