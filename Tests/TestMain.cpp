// MaskMap unit tests. Run MaskMapTests(.exe); it prints results and returns
// a non-zero exit code if anything fails.

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"

using maskmap::Mode;

namespace
{
    void fillNoise (juce::AudioBuffer<float>& b, juce::Random& r)
    {
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int i = 0; i < b.getNumSamples(); ++i)
                b.setSample (ch, i, r.nextFloat() * 2.0f - 1.0f);
    }

    bool identical (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
    {
        for (int ch = 0; ch < a.getNumChannels(); ++ch)
            if (std::memcmp (a.getReadPointer (ch), b.getReadPointer (ch),
                             sizeof (float) * (size_t) a.getNumSamples()) != 0)
                return false;
        return true;
    }

    bool setLayout (MaskMapProcessor& p, int channels)
    {
        auto set = channels == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo();
        juce::AudioProcessor::BusesLayout layout;
        layout.inputBuses.add (set);
        layout.outputBuses.add (set);
        return p.setBusesLayout (layout);
    }
}

//==============================================================================
class PassThroughTests final : public juce::UnitTest
{
public:
    PassThroughTests() : UnitTest ("Pass-through", "MaskMap") {}

    void runTest() override
    {
        for (auto mode : { Mode::Send, Mode::Main })
            for (int channels : { 1, 2 })
                for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0 })
                {
                    beginTest (juce::String ("Bit-identical output, ") + maskmap::modeToString (mode)
                               + ", " + juce::String (channels) + " ch, " + juce::String ((int) sr) + " Hz");

                    MaskMapProcessor p;
                    p.setMode (mode);
                    expect (setLayout (p, channels));
                    p.prepareToPlay (sr, 512);
                    expectEquals (p.getLatencySamples(), 0);

                    juce::Random rng (1234);
                    juce::MidiBuffer midi;
                    for (int blockSize : { 1, 17, 64, 256, 512, 333 })
                    {
                        juce::AudioBuffer<float> buf (channels, blockSize), original;
                        fillNoise (buf, rng);
                        original.makeCopyOf (buf);
                        p.processBlock (buf, midi);
                        expect (identical (buf, original), "output changed");
                    }
                    p.releaseResources();
                }

        beginTest ("Switching modes during playback keeps output bit-identical");
        {
            MaskMapProcessor p;
            p.prepareToPlay (48000.0, 256);
            juce::Random rng (99);
            juce::MidiBuffer midi;
            bool allSame = true;
            for (int block = 0; block < 400; ++block)
            {
                if (block % 7 == 0)
                    p.setMode (p.getMode() == Mode::Main ? Mode::Send : Mode::Main);

                juce::AudioBuffer<float> buf (2, 256), original;
                fillNoise (buf, rng);
                original.makeCopyOf (buf);
                p.processBlock (buf, midi);
                allSame = allSame && identical (buf, original);
            }
            expect (allSame);
        }

        beginTest ("Only mono and stereo (same in and out) are accepted");
        {
            MaskMapProcessor p;
            juce::AudioProcessor::BusesLayout bad;
            bad.inputBuses.add (juce::AudioChannelSet::mono());
            bad.outputBuses.add (juce::AudioChannelSet::stereo());
            expect (! p.checkBusesLayoutSupported (bad));
            expect (setLayout (p, 1));
            expect (setLayout (p, 2));
        }
    }
};

//==============================================================================
class StateTests final : public juce::UnitTest
{
public:
    StateTests() : UnitTest ("State saving", "MaskMap") {}

    void runTest() override
    {
        beginTest ("New instances start in Send mode");
        {
            MaskMapProcessor p;
            expect (p.getMode() == Mode::Send);
        }

        beginTest ("Mode, track name and window sizes survive save/reload");
        {
            juce::MemoryBlock saved;
            {
                MaskMapProcessor p;
                p.setMode (Mode::Main);
                p.setManualTrackName ("Lead Vocal");
                p.setEditorSize (Mode::Main, { 1100, 700 });
                p.getStateInformation (saved);
            }
            MaskMapProcessor restored;
            restored.setStateInformation (saved.getData(), (int) saved.getSize());
            expect (restored.getMode() == Mode::Main);
            expectEquals (restored.getTrackInfo().manualName, juce::String ("Lead Vocal"));
            expectEquals (restored.getEditorSize (Mode::Main).x, 1100);
            expectEquals (restored.getEditorSize (Mode::Main).y, 700);
        }

        beginTest ("Send mode survives save/reload");
        {
            juce::MemoryBlock saved;
            {
                MaskMapProcessor p;
                p.setMode (Mode::Main);
                p.setMode (Mode::Send);
                p.getStateInformation (saved);
            }
            MaskMapProcessor restored;
            restored.setMode (Mode::Main);
            restored.setStateInformation (saved.getData(), (int) saved.getSize());
            expect (restored.getMode() == Mode::Send);
        }

        beginTest ("Garbage state is ignored safely");
        {
            MaskMapProcessor p;
            const char junk[] = "not a MaskMap state";
            p.setStateInformation (junk, (int) sizeof (junk));
            expect (p.getMode() == Mode::Send);
        }

        beginTest ("Only one DAW parameter: Fixes on/off");
        {
            MaskMapProcessor p;
            expectEquals (p.getParameters().size(), 1);
            expectEquals (p.getParameters()[0]->getName (100), juce::String ("Fixes on/off"));
        }
    }
};

//==============================================================================
class EditorTests final : public juce::UnitTest
{
    // If the MASKMAP_SNAPSHOT_DIR environment variable is set, save pictures
    // of the window there (handy for checking the layout without a DAW).
    static void saveSnapshot (juce::Component& c, const char* fileName)
    {
        const auto dir = juce::SystemStats::getEnvironmentVariable ("MASKMAP_SNAPSHOT_DIR", {});
        if (dir.isEmpty())
            return;

        auto image = c.createComponentSnapshot (c.getLocalBounds(), true, 2.0f);
        auto file = juce::File (dir).getChildFile (fileName);
        file.deleteFile();
        juce::FileOutputStream out (file);
        juce::PNGImageFormat().writeImageToStream (image, out);
    }

public:
    EditorTests() : UnitTest ("Window", "MaskMap") {}

    void runTest() override
    {
        beginTest ("Window resizes when the mode changes");
        MaskMapProcessor p;
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        const auto sendSize = editor->getBounds();
        saveSnapshot (*editor, "send.png");

        p.setMode (Mode::Main);
        p.dispatchPendingMessages(); // deliver the async update now
        const auto mainSize = editor->getBounds();
        expect (mainSize.getWidth() > sendSize.getWidth());
        expect (mainSize.getHeight() > sendSize.getHeight());
        saveSnapshot (*editor, "main.png");

        p.setMode (Mode::Send);
        p.dispatchPendingMessages();
        expect (editor->getBounds() == sendSize);
        editor.reset();
    }
};

static PassThroughTests passThroughTests;
static StateTests stateTests;
static EditorTests editorTests;

//==============================================================================
int main()
{
    juce::ScopedJuceInitialiser_GUI init;

    juce::UnitTestRunner runner;
    runner.setAssertOnFailure (false);
    runner.runTestsInCategory ("MaskMap");

    int failures = 0;
    for (int i = 0; i < runner.getNumResults(); ++i)
        failures += runner.getResult (i)->failures;

    std::cout << (failures == 0 ? "\nALL TESTS PASSED\n" : "\nSOME TESTS FAILED\n");
    return failures == 0 ? 0 : 1;
}
