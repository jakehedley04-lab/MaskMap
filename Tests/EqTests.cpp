#include "TestHelpers.h"
#include "Eq/EqDesign.h"

using namespace mm;
using namespace mmtest;

namespace
{
double rmsDb (const juce::AudioBuffer<float>& b, int start, int len)
{
    double ms = 0;
    for (int i = start; i < start + len; ++i)
        ms += (double) b.getSample (0, i) * b.getSample (0, i);
    return 10.0 * std::log10 (juce::jmax (1.0e-20, ms / len));
}

/** Measured gain of the EQ engine at one frequency (steady-state sine). */
double measure (const EqSettings& s, double f, double sr)
{
    EqProcessor eq;
    const int n = (int) (sr * 1.0);
    eq.prepare (sr, 2048, 1);
    eq.setImmediate (EqProcessor::makeSnapshot (s, sr, {}));
    auto in = sine (f, 1.0, sr, 1, 0.25f);
    auto out = in;
    for (int pos = 0; pos < n; pos += 2048)
    {
        juce::AudioBuffer<float> view (out.getArrayOfWritePointers(), 1, pos, juce::jmin (2048, n - pos));
        eq.process (view, view.getNumSamples(), false);
    }
    const int tail = n / 2;
    return rmsDb (out, n - tail, tail) - rmsDb (in, n - tail, tail);
}
} // namespace

class EqEngineTests : public juce::UnitTest
{
public:
    EqEngineTests() : juce::UnitTest ("EQ engine", "eq") {}
    void runTest() override
    {
        const double sr = 48000.0;
        struct Case { const char* name; EqBand band; std::vector<std::pair<double, double>> expectations; };
        auto mk = [] (BandType t, float f, float g, float q, float thr = -30.0f)
        {
            EqBand b;
            b.on = true; b.type = t; b.freq = f; b.gain = g; b.q = q; b.threshold = thr;
            return b;
        };
        std::vector<Case> cases {
            { "Bell +6 dB @ 1 kHz", mk (BandType::Bell, 1000, 6, 1.0f), { { 1000.0, 6.0 }, { 100.0, 0.0 }, { 10000.0, 0.0 } } },
            { "Bell -4 dB @ 300 Hz", mk (BandType::Bell, 300, -4, 0.7f), { { 300.0, -4.0 } } },
            { "Low shelf +6 dB @ 200 Hz", mk (BandType::LowShelf, 200, 6, 0.707f), { { 30.0, 6.0 }, { 5000.0, 0.0 } } },
            { "High shelf -6 dB @ 5 kHz", mk (BandType::HighShelf, 5000, -6, 0.707f), { { 18000.0, -6.0 }, { 200.0, 0.0 } } },
            { "Low cut @ 100 Hz", mk (BandType::LowCut, 100, 0, 0.707f), { { 100.0, -3.01 }, { 2000.0, 0.0 } } },
            { "High cut @ 5 kHz", mk (BandType::HighCut, 5000, 0, 0.707f), { { 5000.0, -3.01 }, { 200.0, 0.0 } } },
            { "Dynamic bell -6 dB @ 1 kHz (always over threshold)", mk (BandType::DynamicBell, 1000, -6, 1.0f, -60.0f), { { 1000.0, -6.0 }, { 100.0, 0.0 } } },
        };
        for (auto& c : cases)
        {
            beginTest (juce::String ("Frequency response matches settings within 0.5 dB: ") + c.name);
            EqSettings s;
            s.bands[0] = c.band;
            for (auto& [f, expectedDb] : c.expectations)
            {
                const double measured = measure (s, f, sr);
                expectWithinAbsoluteError (measured, expectedDb, 0.5, "at " + juce::String (f) + " Hz");
                if (c.band.type != BandType::DynamicBell)
                    expectWithinAbsoluteError (measured, bandResponseDb (c.band, f, sr), 0.5, "vs drawn curve at " + juce::String (f) + " Hz");
            }
        }

        beginTest ("Below threshold, a dynamic bell does nothing");
        {
            EqSettings s;
            s.bands[0] = mk (BandType::DynamicBell, 1000, -6, 1.0f, -10.0f); // sine at -12 dBFS is below
            expectWithinAbsoluteError (measure (s, 1000.0, sr), 0.0, 0.5);
        }

        beginTest ("Zero latency: the impulse response starts at sample 0");
        {
            EqSettings s;
            s.bands[0] = mk (BandType::Bell, 2000, 6, 1.0f);
            EqProcessor eq;
            eq.prepare (sr, 512, 1);
            eq.setImmediate (EqProcessor::makeSnapshot (s, sr, {}));
            juce::AudioBuffer<float> imp (1, 512);
            imp.clear();
            imp.setSample (0, 0, 1.0f);
            eq.process (imp, 512, false);
            // with the 20 ms fade-in starting at 0 the first sample is dry*1 + (wet-dry)*step: still non-zero at n = 0
            expect (std::abs (imp.getSample (0, 0)) > 0.5f);
            int peak = 0;
            for (int i = 0; i < 512; ++i)
                if (std::abs (imp.getSample (0, i)) > std::abs (imp.getSample (0, peak))) peak = i;
            expectEquals (peak, 0);
        }
    }
};

class EqPluginTests : public juce::UnitTest
{
public:
    EqPluginTests() : juce::UnitTest ("EQ in the plugin", "eq") {}
    void runTest() override
    {
        const double sr = 48000.0;

        beginTest ("Flat EQ: Send output is bit-identical to its input");
        {
            MaskMapProcessor p;
            p.setPlayConfigDetails (2, 2, sr, 512);
            p.prepareToPlay (sr, 512);
            expectEquals (p.getLatencySamples(), 0, "reports zero latency");
            auto in = pinkNoise (2.0, sr, 2, 1);
            auto out = in;
            process (p, out);
            bool identical = true;
            for (int c = 0; c < 2; ++c)
                identical &= std::memcmp (in.getReadPointer (c), out.getReadPointer (c), sizeof (float) * (size_t) in.getNumSamples()) == 0;
            expect (identical);
        }

        beginTest ("Pass-through: output bit-identical even with bands set");
        {
            MaskMapProcessor p;
            p.setPlayConfigDetails (2, 2, sr, 512);
            EqBand b;
            b.on = true; b.type = BandType::Bell; b.freq = 500; b.gain = -6; b.q = 1;
            p.setBandFromUser (0, b);
            p.setPassthrough (true);
            p.prepareToPlay (sr, 512);
            Registry::getInstance()->runWorkerOnce();
            auto in = pinkNoise (2.0, sr, 2, 2);
            auto out = in;
            process (p, out);
            bool identical = true;
            for (int c = 0; c < 2; ++c)
                identical &= std::memcmp (in.getReadPointer (c), out.getReadPointer (c), sizeof (float) * (size_t) in.getNumSamples()) == 0;
            expect (identical);

            beginTest ("...and with pass-through off the EQ is applied");
            p.setPassthrough (false);
            Registry::getInstance()->runWorkerOnce();
            auto tone = sine (500.0, 1.0, sr, 2, 0.25f);
            auto toneOut = tone;
            process (p, toneOut);
            const int tail = 24000;
            expectWithinAbsoluteError (rmsDb (toneOut, 48000 - tail, tail) - rmsDb (tone, 48000 - tail, tail), -6.0, 0.5);
        }

        beginTest ("Toggling pass-through and moving parameters during playback: no clicks, no audio-thread allocations");
        {
            MaskMapProcessor p;
            p.setPlayConfigDetails (2, 2, sr, 256);
            p.prepareToPlay (sr, 256);
            auto in = sine (120.0, 4.0, sr, 2, 0.5f);
            auto out = in;
            juce::MidiBuffer midi;
            float maxStepIn = 0, maxStepOut = 0;
            for (int i = 1; i < in.getNumSamples(); ++i)
                maxStepIn = juce::jmax (maxStepIn, std::abs (in.getSample (0, i) - in.getSample (0, i - 1)));

            int allocs = 0;
            for (int pos = 0, block = 0; pos < out.getNumSamples(); pos += 256, ++block)
            {
                if (block % 20 == 5)
                {
                    EqBand b;
                    b.on = true; b.type = BandType::Bell; b.freq = 120.0f; b.gain = (block % 40 == 5) ? 9.0f : -9.0f; b.q = 1.0f;
                    p.setBandFromUser (0, b);
                    Registry::getInstance()->runWorkerOnce(); // coefficient worker (off the audio thread)
                }
                if (block % 30 == 17)
                    p.setPassthrough (! p.getPassthrough());
                juce::AudioBuffer<float> view (out.getArrayOfWritePointers(), 2, pos, juce::jmin (256, out.getNumSamples() - pos));
                resetAllocationCount();
                setCountAllocationsOnThisThread (true);
                p.processBlock (view, midi);
                setCountAllocationsOnThisThread (false);
                allocs += allocationCount();
            }
            for (int i = 1; i < out.getNumSamples(); ++i)
                maxStepOut = juce::jmax (maxStepOut, std::abs (out.getSample (0, i) - out.getSample (0, i - 1)));
            logMessage ("max step in " + juce::String (maxStepIn, 4) + ", out " + juce::String (maxStepOut, 4));
            // a 120 Hz sine through at most +9 dB has steps up to ~3x the input's; a click would be far bigger
            expectLessThan (maxStepOut, maxStepIn * 3.5f, "no discontinuities");
            expectEquals (allocs, 0, "allocations on the audio thread");
        }

        beginTest ("EQ settings and pass-through survive saving and reloading");
        {
            juce::MemoryBlock state;
            EqSettings before;
            {
                MaskMapProcessor p;
                EqBand b;
                b.on = true; b.type = BandType::LowShelf; b.freq = 180; b.gain = -3.5f; b.q = 0.7f;
                p.setBandFromUser (2, b);
                EqBand d;
                d.on = true; d.type = BandType::DynamicBell; d.freq = 2500; d.gain = -4; d.q = 2; d.threshold = -24;
                p.setBandFromUser (5, d);
                p.setPassthrough (true);
                before = p.getEqSettings();
                p.getStateInformation (state);
            }
            MaskMapProcessor q;
            q.setStateInformation (state.getData(), (int) state.getSize());
            expect (q.getEqSettings().approxEquals (before));
            expect (q.getPassthrough());
            expect (q.getMode() == MaskMapProcessor::Mode::Send);
        }
    }
};

static EqEngineTests eqEngineTests;
static EqPluginTests eqPluginTests;
