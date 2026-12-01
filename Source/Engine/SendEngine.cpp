#include "SendEngine.h"

namespace maskmap
{
    // 4096-point FFT, no overlap: about the same CPU per sample as 2048, but
    // a 2048-point FFT can't separate the 1/3-octave bands below ~100 Hz.
    static constexpr int kFftOrder = 12;

    SendEngine::SendEngine (Host h) : host (std::move (h))
    {
        uuid = juce::Uuid().toDashedString();
    }

    SendEngine::~SendEngine() { deactivate(); }

    void SendEngine::prepare (double sr, int maxBlock)
    {
        const juce::ScopedLock sl (analysisLock);
        sampleRate = sr > 0 ? sr : 48000.0;
        decimation = sampleRate >= 176400.0 ? 4 : (sampleRate >= 88200.0 ? 2 : 1);
        analysisRate = sampleRate / decimation;

        const int fifoSize = juce::jmax (8192, (int) (sampleRate * 0.5));
        fifo.prepare (1, fifoSize);
        monoScratch.assign ((size_t) juce::jmax (maxBlock, 512), 0.0f);
        pullBuf.assign ((size_t) fifoSize, 0.0f);
        analysisBuf.assign ((size_t) (1 << kFftOrder), 0.0f);
        fftScratch.assign ((size_t) (2 << kFftOrder), 0.0f);
        analysisFill = 0; fftCount = 0; powerSum.fill (0.0);
        consumedTotal = frameStartTotal = 0; lastSkipped = 0;
        skippedSamples = 0; pushedSamples = 0; audioTotal = 0;
        dec1.reset(); dec2.reset();

        eq.prepare (sampleRate);
        eq.setTargets (getFixes(), 0.0f);
        trigFreqCached.fill (0.0f);
        for (auto& s : trigState1) s.reset();
        for (auto& s : trigState2) s.reset();
        trigEnv.fill (0.0f);
    }

    void SendEngine::activate()
    {
        if (active.exchange (true)) return;
        auto& reg = Registry::get();
        const int s = reg.claimSlot (token);
        slot.store (s);
        idWritten = false;
        if (s >= 0) reg.writeApplied (s, getFixes());
        SharedAnalysisThread::addClient (this);
    }

    void SendEngine::deactivate()
    {
        if (! active.exchange (false)) return;
        SharedAnalysisThread::removeClient (this);
        const int s = slot.exchange (-1);
        Registry::get().releaseSlot (s, token);
        status.store ((int) Status::notConnected);
    }

    void SendEngine::restoreFixes (const FixSettings& fx)
    {
        {
            const juce::ScopedLock sl (dataLock);
            fixes = fx;
        }
        eq.setTargets (fx, 0.0f);
        Registry::get().writeApplied (slot.load(), fx);
    }

    //==========================================================================
    void SendEngine::noteBypassed() noexcept
    {
        const int s = slot.load (std::memory_order_relaxed);
        if (s >= 0) Registry::get().mem().slots[s].bypassedMs.store (1); // flag; the analysis pass timestamps it
    }

    void SendEngine::processAudio (juce::AudioBuffer<float>& buffer, int numChannels, const PlayInfo& play, bool localFixesOn) noexcept
    {
        auto& reg = Registry::get();
        const int n = buffer.getNumSamples();

        // --- 1. analysis copy (BEFORE the fix EQ, B2) ---
        if (active.load (std::memory_order_relaxed))
        {
            blockTimeline.store (play.timeSec, std::memory_order_relaxed);
            blockStartTotal.store (audioTotal, std::memory_order_relaxed);
            playing.store (play.playing, std::memory_order_relaxed);

            const int chans = std::min (numChannels, buffer.getNumChannels());
            const bool needTriggers = [&]
            {
                const int s = slot.load (std::memory_order_relaxed);
                if (s < 0) return false;
                for (int k = 0; k < kMaxTriggers; ++k)
                    if (reg.mem().slots[s].triggerFreq[k].load (std::memory_order_relaxed) > 0.0f) return true;
                return false;
            }();

            for (int start = 0; start < n && chans > 0; start += (int) monoScratch.size())
            {
                const int len = std::min ((int) monoScratch.size(), n - start);
                float* mono = monoScratch.data();
                juce::FloatVectorOperations::copy (mono, buffer.getReadPointer (0, start), len);
                if (chans > 1)
                {
                    juce::FloatVectorOperations::add (mono, buffer.getReadPointer (1, start), len);
                    juce::FloatVectorOperations::multiply (mono, 0.5f, len);
                }

                if (needTriggers) publishTriggers (mono, len);

                if (! play.playing) { audioTotal += len; continue; }

                const auto range = juce::FloatVectorOperations::findMinAndMax (mono, len);
                const float peak = std::max (std::abs (range.getStart()), std::abs (range.getEnd()));
                if (peak < 0.000316f) // below about -70 dBFS: silent, skip analysis
                {
                    skippedSamples.fetch_add (len, std::memory_order_relaxed);
                }
                else
                {
                    signalSeen.store (true, std::memory_order_relaxed);
                    const float* chPtr[1] = { mono };
                    fifo.push (chPtr, len);
                    pushedSamples.fetch_add (len, std::memory_order_relaxed);
                }
                audioTotal += len;
            }
        }

        // --- 2. the fix EQ (only does anything if fixes exist) ---
        const bool bypassFixes = ! localFixesOn || ! reg.fixesEnabled() || reg.compareBefore();
        const float extraGain = reg.compareBefore() ? reg.compareGainDb() : 0.0f;
        eq.process (buffer, numChannels, bypassFixes, extraGain, reg.mem());
    }

    void SendEngine::publishTriggers (const float* mono, int n) noexcept
    {
        auto& s = Registry::get().mem().slots[slot.load (std::memory_order_relaxed)];
        // amplitude follower: ~5 ms attack, ~40 ms release (fast in dB terms)
        const float att = 1.0f - std::exp (-1.0f / (0.005f * (float) sampleRate));
        const float rel = 1.0f - std::exp (-1.0f / (0.040f * (float) sampleRate));

        for (int k = 0; k < kMaxTriggers; ++k)
        {
            const float f = s.triggerFreq[k].load (std::memory_order_relaxed);
            if (f <= 0.0f) { trigFreqCached[(size_t) k] = 0.0f; continue; }
            if (f != trigFreqCached[(size_t) k])
            {
                trigFreqCached[(size_t) k] = f;
                trigCoeffs[(size_t) k] = design::bandPass (sampleRate, f, 1.4);
                trigState1[(size_t) k].reset(); trigState2[(size_t) k].reset();
                trigEnv[(size_t) k] = 0.0f;
            }
            float env = trigEnv[(size_t) k];
            const auto& c = trigCoeffs[(size_t) k];
            auto& s1 = trigState1[(size_t) k];
            auto& s2 = trigState2[(size_t) k];
            for (int i = 0; i < n; ++i)
            {
                const float y = std::abs (s2.process (c, s1.process (c, mono[i])));
                env += (y - env) * (y > env ? att : rel);
            }
            if (env < 1.0e-14f) env = 0.0f;
            trigEnv[(size_t) k] = env;
            // amplitude -> roughly the same scale as the band levels the Main sees
            s.triggerEnvDb[k].store (powerToDb ((double) env * env * 0.6), std::memory_order_relaxed);
        }
    }

    //==========================================================================
    void SendEngine::runAnalysis()
    {
        const juce::ScopedLock sl (analysisLock);
        auto& reg = Registry::get();
        const int s = slot.load();

        // Connection status
        status.store ((int) (s < 0 ? Status::notConnected : (reg.isMainAlive() ? Status::connected : Status::noMain)));

        // Activity light (on/off only)
        if (signalSeen.exchange (false)) activityHold = 3;
        else if (activityHold > 0) --activityHold;
        activityOn.store (activityHold > 0);

        if (s < 0)
        {
            // Registry was full: try again now and then.
            const int ns = reg.claimSlot (token);
            if (ns >= 0) { slot.store (ns); idWritten = false; reg.writeApplied (ns, getFixes()); }
            fifo.reset();
            return;
        }

        reg.heartbeat (s);
        auto& mem = reg.mem().slots[s];
        if (mem.bypassedMs.load() == 1) mem.bypassedMs.store (Registry::nowMs());

        // Identity
        const auto name = host.trackName ? host.trackName() : juce::String();
        const auto colour = host.trackColour ? host.trackColour() : std::nullopt;
        const auto id = getUuid();
        if (! idWritten || name != lastIdName || colour != lastIdColour || id != lastIdUuid)
        {
            reg.writeIdentity (s, id, name, colour);
            lastIdName = name; lastIdColour = colour; lastIdUuid = id; idWritten = true;
        }

        // New fixes from the Main?
        FixSettings incoming;
        uint32_t version = 0;
        if (reg.readFixes (s, incoming, version) && version != 0 && version != lastFixVersion)
        {
            lastFixVersion = version;
            bool changed;
            {
                const juce::ScopedLock dl (dataLock);
                changed = incoming != fixes;
                fixes = incoming;
            }
            if (changed)
            {
                eq.setTargets (incoming, 1.0f);
                reg.writeApplied (s, incoming);
                if (host.fixesChanged) host.fixesChanged();
            }
        }

        // Which tracks trigger our dynamic bands?
        {
            const auto fx = getFixes();
            for (int i = 0; i < kMaxFixBands; ++i)
            {
                int trigSlotIndex = -1, k = 0;
                if (i < fx.numBands && fx.bands[i].isDynamic())
                {
                    trigSlotIndex = reg.findSlotByUuid (fx.bands[i].getTrigger());
                    if (trigSlotIndex >= 0)
                    {
                        // find the trigger index the Main assigned for this frequency
                        k = -1;
                        for (int t = 0; t < kMaxTriggers; ++t)
                            if (std::abs (reg.mem().slots[trigSlotIndex].triggerFreq[t].load() - fx.bands[i].triggerFreq) < 0.5f) { k = t; break; }
                        if (k < 0) trigSlotIndex = -1;
                    }
                }
                eq.setTriggerSlot (i, trigSlotIndex, juce::jmax (0, k));
            }
        }

        // Band analysis
        const int ready = fifo.getNumReady();
        if (ready > 0) analyseSamples (ready);

        // Account for silent stretches (no samples were pushed for them)
        const auto skipped = skippedSamples.load();
        consumedTotal += skipped - lastSkipped;
        lastSkipped = skipped;

        const double framePeriod = sampleRate * (reg.ecoMode() ? 0.2 : 0.1);
        if (playing.load() && consumedTotal - frameStartTotal >= (int64_t) framePeriod)
            emitFrame (fftCount == 0);
    }

    void SendEngine::analyseSamples (int count)
    {
        float* dst[1] = { pullBuf.data() };
        const int got = fifo.pull (dst, juce::jmin (count, (int) pullBuf.size()));
        consumedTotal += got;

        float* data = pullBuf.data();
        int n = got;
        if (decimation >= 2) n = dec1.process (data, n, data);
        if (decimation >= 4) n = dec2.process (data, n, data);

        const auto& tools = SpectrumTools::get (kFftOrder);
        const int N = tools.size();
        int i = 0;
        while (i < n)
        {
            const int take = juce::jmin (N - analysisFill, n - i);
            std::memcpy (analysisBuf.data() + analysisFill, data + i, sizeof (float) * (size_t) take);
            analysisFill += take; i += take;
            if (analysisFill == N)
            {
                std::array<double, kNumBands> p {};
                tools.bandPowers (analysisBuf.data(), analysisRate, p.data(), fftScratch.data());
                for (int b = 0; b < kNumBands; ++b) powerSum[(size_t) b] += p[(size_t) b];
                ++fftCount;
                analysisFill = 0;
            }
        }
    }

    void SendEngine::emitFrame (bool silent)
    {
        std::array<float, kNumBands> db {};
        if (silent || fftCount == 0) db.fill (kMinDb);
        else for (int b = 0; b < kNumBands; ++b) db[(size_t) b] = powerToDb (powerSum[(size_t) b] / fftCount);

        const double t = blockTimeline.load() + (double) (consumedTotal - blockStartTotal.load()) / sampleRate;
        int32_t flags = frameflags::playing;
        if (silent || fftCount == 0) { flags |= frameflags::silent; ++framesSkippedSilent; }

        Registry::get().pushFrame (slot.load(), (float) t, flags, db.data());
        ++framesSent;

        powerSum.fill (0.0);
        fftCount = 0;
        frameStartTotal = consumedTotal;
    }
}
