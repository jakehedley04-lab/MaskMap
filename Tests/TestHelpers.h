#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "PluginProcessor.h"
#include "Core/AnalysisThread.h"
#include "Engine/Analysis.h"

using namespace maskmap;

//==============================================================================
/** A fake DAW transport. */
struct FakePlayHead final : juce::AudioPlayHead
{
    bool playing = true;
    double time = 0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setIsPlaying (playing);
        p.setTimeInSeconds (time);
        return p;
    }
};

/** Test signals: white/pink noise, optionally band-limited, shelved and gated. */
struct Signal
{
    juce::Random rng;
    bool pink = true;
    float gain = 1.0f;
    double sr = 48000.0, t = 0;
    std::vector<std::pair<BiquadCoeffs, BiquadState>> filters;
    std::function<bool (double)> gate;
    float sineFreq = 0; double phase = 0;
    float b[7] {};

    explicit Signal (int seed) : rng (seed) {}

    Signal& bandLimit (float lo, float hi)
    {
        if (lo > 0) for (int i = 0; i < 2; ++i) filters.push_back ({ design::highPass (sr, lo, 0.707), {} });
        if (hi > 0) for (int i = 0; i < 2; ++i) filters.push_back ({ design::lowPass (sr, hi, 0.707), {} });
        return *this;
    }
    Signal& lowShelf (float f, float db) { filters.push_back ({ design::lowShelf (sr, f, 0.707, db), {} }); return *this; }
    Signal& level (float db) { gain = dbToGain (db); return *this; }

    float next()
    {
        float x;
        if (sineFreq > 0) { x = (float) std::sin (phase); phase += 2.0 * kPi * sineFreq / sr; }
        else
        {
            const float w = rng.nextFloat() * 2.0f - 1.0f;
            if (pink)
            {
                b[0] = 0.99886f * b[0] + w * 0.0555179f; b[1] = 0.99332f * b[1] + w * 0.0750759f;
                b[2] = 0.96900f * b[2] + w * 0.1538520f; b[3] = 0.86650f * b[3] + w * 0.3104856f;
                b[4] = 0.55000f * b[4] + w * 0.5329522f; b[5] = -0.7616f * b[5] - w * 0.0168980f;
                x = (b[0] + b[1] + b[2] + b[3] + b[4] + b[5] + b[6] + w * 0.5362f) * 0.11f;
                b[6] = w * 0.115926f;
            }
            else x = w * 0.3f;
        }
        for (auto& [c, s] : filters) x = s.process (c, x);
        const bool on = gate ? gate (t) : true;
        t += 1.0 / sr;
        return on ? x * gain : 0.0f;
    }

    void fill (juce::AudioBuffer<float>& buf)
    {
        for (int i = 0; i < buf.getNumSamples(); ++i)
        {
            const float x = next();
            for (int ch = 0; ch < buf.getNumChannels(); ++ch) buf.setSample (ch, i, x);
        }
    }
};

//==============================================================================
/** A whole "DAW session": a Main on the master bus and Sends on tracks,
    processed block by block, with the shared analysis thread driven by hand
    (one pass per 100 ms of audio, like the real thread). */
struct Session
{
    double sr = 48000.0;
    int block = 512;
    FakePlayHead ph;
    std::unique_ptr<MaskMapProcessor> main;
    struct Track { std::unique_ptr<MaskMapProcessor> p; std::shared_ptr<Signal> sig; juce::String name; bool removed = false; };
    std::vector<Track> tracks;
    int64_t sinceLastPass = 0;
    juce::MidiBuffer midi;
    juce::AudioBuffer<float> masterOut;
    std::function<void()> afterPass;
    double maskmapMs = 0;   // time spent inside MaskMap only (processBlock + analysis passes)
    std::function<void (int trackIndex, const juce::AudioBuffer<float>& in, const juce::AudioBuffer<float>& out)> onTrackBlock;

    explicit Session (bool withMain = true, int blockSize = 512)
    {
        block = blockSize;
        SharedAnalysisThread::setManualMode (true);
        Registry::get().resetForTests();
        if (withMain)
        {
            main = std::make_unique<MaskMapProcessor>();
            main->setPlayHead (&ph);
            main->setMode (Mode::Main, true);
            main->prepareToPlay (sr, block);
            engine().setEco (false);
        }
    }

    ~Session()
    {
        tracks.clear();
        main.reset();
    }

    MainEngine& engine() { return *main->getMainEngine(); }

    MaskMapProcessor& addTrack (const juce::String& name, std::shared_ptr<Signal> sig)
    {
        Track t;
        t.p = std::make_unique<MaskMapProcessor>();
        t.p->setPlayHead (&ph);
        juce::AudioProcessor::TrackProperties props;
        props.name = name;
        t.p->updateTrackProperties (props);
        t.p->prepareToPlay (sr, block);
        t.sig = std::move (sig);
        t.name = name;
        tracks.push_back (std::move (t));
        return *tracks.back().p;
    }

    void removeTrack (int i) { tracks[(size_t) i].p.reset(); tracks[(size_t) i].removed = true; }

    void pass()
    {
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        SharedAnalysisThread::runPassNow();
        maskmapMs += juce::Time::getMillisecondCounterHiRes() - t0;
        if (afterPass) afterPass();
    }

    void run (double seconds)
    {
        const int blocks = (int) std::ceil (seconds * sr / block);
        juce::AudioBuffer<float> master (2, block), buf (2, block), in (2, block);
        for (int k = 0; k < blocks; ++k)
        {
            master.clear();
            for (size_t i = 0; i < tracks.size(); ++i)
            {
                auto& t = tracks[i];
                if (t.removed) continue;
                if (ph.playing) t.sig->fill (buf); else buf.clear();
                if (onTrackBlock) in.makeCopyOf (buf);
                const auto t0 = juce::Time::getMillisecondCounterHiRes();
                t.p->processBlock (buf, midi);
                maskmapMs += juce::Time::getMillisecondCounterHiRes() - t0;
                if (onTrackBlock) onTrackBlock ((int) i, in, buf);
                for (int ch = 0; ch < 2; ++ch) master.addFrom (ch, 0, buf, ch, 0, block);
            }
            if (main != nullptr)
            {
                masterOut.makeCopyOf (master);
                const auto t0 = juce::Time::getMillisecondCounterHiRes();
                main->processBlock (master, midi);
                maskmapMs += juce::Time::getMillisecondCounterHiRes() - t0;
            }
            if (ph.playing) ph.time += block / sr;
            sinceLastPass += block;
            while (sinceLastPass >= 4800) { sinceLastPass -= 4800; pass(); }
        }
    }

    std::shared_ptr<const MainResults> results() { engine().forceResultsUpdate(); return engine().getResults(); }

    /** Writes test audio to a temporary WAV and loads it as a reference. */
    bool loadReference (std::shared_ptr<Signal> sig, double seconds, int slot = 0)
    {
        auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("maskmap_ref", ".wav");
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> os (file.createOutputStream().release());
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (os.get(), sr, 2, 24, {}, 0));
            if (w == nullptr) return false;
            os.release();
            juce::AudioBuffer<float> b (2, 4800);
            for (int i = 0; i < (int) (seconds * 10); ++i) { sig->fill (b); w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples()); }
        }
        engine().loadReference (slot, file);
        for (int i = 0; i < 2000; ++i)
        {
            SharedAnalysisThread::runPassNow();
            auto r = results();
            if (r->refs[(size_t) slot].ready) { file.deleteFile(); return true; }
            if (r->refs[(size_t) slot].error.isNotEmpty()) break;
        }
        file.deleteFile();
        return false;
    }
};

inline float maxResponseStep (const FixSettings& a, const FixSettings& b)
{
    const auto ra = a.responseAtBands (1.0f, true), rb = b.responseAtBands (1.0f, true);
    float m = 0;
    for (int i = 0; i < kNumBands; ++i) m = std::max (m, std::abs (ra[(size_t) i] - rb[(size_t) i]));
    return m;
}

inline bool identical (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
{
    for (int ch = 0; ch < a.getNumChannels(); ++ch)
        if (std::memcmp (a.getReadPointer (ch), b.getReadPointer (ch), sizeof (float) * (size_t) a.getNumSamples()) != 0)
            return false;
    return true;
}
