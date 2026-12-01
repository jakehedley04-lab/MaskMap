#include "MainEngine.h"
#include "Analysis.h"
#include "Matcher.h"
#include "../Core/Phrases.h"

namespace maskmap
{
    namespace
    {
        constexpr int kFftOrder = 12;           // 4096-point for the master + references (G3)
        constexpr int kRecentFrames = 600;      // 60 s
        constexpr double kProfileHalfLife = 180.0;
        constexpr int kLiveFrames = 100;        // 10 s live window
    }

    //==========================================================================
    struct MainEngine::RefJob
    {
        juce::File file;
        std::unique_ptr<juce::AudioFormatReader> reader;
        bool opened = false;
        int64_t pos = 0, length = 0;
        double sr = 44100.0, aRate = 44100.0;
        int channels = 2, decim = 1;
        BiquadCoeffs pre, rlb;
        BiquadState st[2][2];
        Decimator2 d1, d2;
        juce::AudioBuffer<float> chunk;
        std::vector<float> mono, fftBuf, scratch;
        int fill = 0;
        double ms = 0; int64_t frameN = 0, frameTarget = 4410;
        std::array<double, kNumBands> pow {}, ltas {};
        int ffts = 0, ltasFrames = 0;
        LoudnessAccumulator loud;
        std::array<double, 30> stRing {}; int stc = 0, stp = 0;
    };

    //==========================================================================
    MainEngine::MainEngine (Host h, uint64_t t) : host (std::move (h)), token (t)
    {
        formats.registerBasicFormats();
        results = std::make_shared<MainResults>();
        lanes.reserve (kMaxLanes);
        matcher = std::make_unique<Matcher> (*this);
        for (auto& r : refs) r.info.progress = -1.0f;
    }

    MainEngine::~MainEngine()
    {
        deactivate();
    }

    void MainEngine::prepare (double sr, int)
    {
        const juce::ScopedLock sl (engineLock);
        sampleRate = sr > 0 ? sr : 48000.0;
        decimation = sampleRate >= 176400.0 ? 4 : (sampleRate >= 88200.0 ? 2 : 1);
        analysisRate = sampleRate / decimation;

        const int cap = juce::jmax (16384, (int) (sampleRate * 0.5));
        fifo.prepare (2, cap);
        pullBuf.setSize (2, cap);
        monoBuf.assign ((size_t) cap, 0.0f);
        fftWindow.assign ((size_t) (1 << kFftOrder), 0.0f);
        fftScratch.assign ((size_t) (2 << kFftOrder), 0.0f);
        fftFill = 0;
        kPre = design::kPreFilter (sampleRate);
        kRlb = design::kRlbFilter (sampleRate);
        for (auto& a : kState) for (auto& s : a) s.reset();
        decA.reset(); decB.reset();
        framePow.fill (0.0); frameFfts = 0; frameMs = 0; frameSamples = 0;
        frameSamplesTarget = (int64_t) (sampleRate * 0.1);
        lastSkipped = skippedSamples.load();

        if (recent.empty()) recent.resize ((size_t) kRecentFrames);
        if (histTag.empty())
        {
            const juce::ScopedLock hl (historyLock);
            histCapacityValue = eco ? 6000 : 9000;     // 10 or 15 minutes
            histTag.assign ((size_t) histCapacityValue, -1);
            histMasterLevelArr.assign ((size_t) histCapacityValue * kNumBands, 0);
            histMasterMsArr.assign ((size_t) histCapacityValue, 0.0f);
            histCapture.assign ((size_t) histCapacityValue, 0);
        }
    }

    void MainEngine::activate()
    {
        if (active.exchange (true)) return;
        lostNotified = false;
        Registry::get().tryClaimMain (token);
        SharedAnalysisThread::addClient (this);
    }

    void MainEngine::deactivate()
    {
        if (! active.exchange (false)) return;
        SharedAnalysisThread::removeClient (this);
        auto& reg = Registry::get();
        if (reg.isMain (token)) reg.setCompare (false, 0.0f);
        reg.releaseMain (token);
        const juce::ScopedLock sl (engineLock);
        if (matcher != nullptr && matcher->isRunning()) matcher->stop ("Stopped.");
    }

    //==========================================================================
    void MainEngine::processAudio (const juce::AudioBuffer<float>& buffer, int numChannels, const PlayInfo& play) noexcept
    {
        if (! active.load (std::memory_order_relaxed)) return;
        blockTimeline.store (play.timeSec, std::memory_order_relaxed);
        playing.store (play.playing, std::memory_order_relaxed);
        if (! play.playing) return;

        const int n = buffer.getNumSamples();
        const int chans = std::min (numChannels, buffer.getNumChannels());
        if (chans <= 0) return;

        float peak = 0;
        for (int ch = 0; ch < chans; ++ch) peak = std::max (peak, buffer.getMagnitude (ch, 0, n));
        if (peak < 0.000316f) { skippedSamples.fetch_add (n, std::memory_order_relaxed); return; }

        const float* ptrs[2] = { buffer.getReadPointer (0), buffer.getReadPointer (chans > 1 ? 1 : 0) };
        fifo.push (ptrs, n);
        signalPresent.store (true, std::memory_order_relaxed);
    }

    //==========================================================================
    void MainEngine::runAnalysis()
    {
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        const juce::ScopedLock sl (engineLock);
        if (! active.load()) return;

        syncRoleAndSettings();
        discoverTracks();
        readMasterAudio();
        updateTriggers();
        runReferenceJobs (25.0);

        const auto now = Registry::nowMs();
        if (now - lastFrameWallMs > 500) matcher->noteStopped (true);

        const int every = eco ? 10 : 5;
        if ((liveMode && framesSinceResults >= every) || resultsDirty)
            computeResults();
        else if (++partialCounter >= 5 && (matcher->isRunning() || std::any_of (refs.begin(), refs.end(), [] (const RefSlot& r) { return r.job != nullptr; })))
            computeResults();

        const auto dt = juce::Time::getMillisecondCounterHiRes() - t0;
        analysisMsAccum += dt;
        if (t0 - analysisWindowStart > 1000.0)
        {
            analysisMsPerSecond = analysisMsAccum * 1000.0 / (t0 - analysisWindowStart);
            analysisMsAccum = 0; analysisWindowStart = t0;
        }
    }

    void MainEngine::syncRoleAndSettings()
    {
        auto& reg = Registry::get();
        if (! reg.isMain (token) && ! reg.tryClaimMain (token))
        {
            if (! lostNotified)
            {
                lostNotified = true;
                if (host.lostMainRole) host.lostMainRole();
            }
            return;
        }
        reg.mainHeartbeat (token);
        reg.setEcoMode (eco);
    }

    void MainEngine::discoverTracks()
    {
        auto& reg = Registry::get();
        const auto now = Registry::nowMs();
        std::vector<char> seen (lanes.size(), 0);
        Registry::Identity id;
        Registry::Frame frames[kFrameRing];

        for (int i = 0; i < kMaxSlots; ++i)
        {
            if (! reg.isSlotAlive (i) || ! reg.readIdentity (i, id) || id.uuid.isEmpty()) continue;

            int li = -1;
            for (int l = 0; l < (int) lanes.size(); ++l) if (lanes[(size_t) l].uuid == id.uuid) { li = l; break; }
            if (li < 0)
            {
                if ((int) lanes.size() >= kMaxLanes) continue;
                Lane lane;
                lane.uuid = id.uuid;
                {
                    const juce::ScopedLock hl (historyLock);   // the heatmap reads 'lanes'
                    lanes.push_back (lane);
                }
                profPre.push_back ({});
                profPost.push_back ({});
                seen.push_back (0);
                li = (int) lanes.size() - 1;
            }

            auto& lane = lanes[(size_t) li];
            seen[(size_t) li] = 1;
            const auto owner = reg.slotOwner (i);
            if (lane.slot != i || lane.owner != owner)
            {
                lane.slot = i; lane.owner = owner;
                lane.lastCounter = reg.mem().slots[i].frameCount.load();
                FixSettings applied;
                if (reg.readApplied (i, applied)) lane.fix = applied;   // carry on from fixes it already has
                respDirty = true; resultsDirty = true;
            }
            if (! lane.alive) { lane.alive = true; resultsDirty = true; }
            if (lane.name != id.name) { lane.name = id.name; lane.nameKind = instrumentFromName (id.name); lane.kind = lane.nameKind; resultsDirty = true; }
            lane.colour = id.colour;
            const auto by = reg.mem().slots[i].bypassedMs.load();
            const bool bypassed = by > 1 && now - by < 1000;
            if (bypassed != lane.bypassed) { lane.bypassed = bypassed; respDirty = true; }

            const int got = reg.readNewFrames (i, lane.lastCounter, frames, kFrameRing);
            if (got > 0)
            {
                const auto& f = frames[got - 1];
                lane.latestPre = f.bandsDb;
                lane.latestSilent = (f.flags & frameflags::silent) != 0;
                lane.latestRecvMs = now;
            }
        }

        for (size_t l = 0; l < lanes.size(); ++l)
            if (! seen[l] && lanes[l].alive)
            {
                lanes[l].alive = false;
                lanes[l].slot = -1;
                respDirty = true; resultsDirty = true;
            }
    }

    void MainEngine::ensureResponses()
    {
        if (! respDirty && cachedResp.size() == lanes.size()) return;
        std::vector<FixSettings> fx;
        for (const auto& l : lanes) fx.push_back (l.fix);
        cachedResp = buildResponses (lanes, fx);
        respDirty = false;
    }

    void MainEngine::writeFixesToSends()
    {
        auto& reg = Registry::get();
        for (const auto& l : lanes)
            if (l.alive && l.slot >= 0) reg.writeFixes (l.slot, l.fix);
        respDirty = true;
        resultsDirty = true;
        updateTriggers();
    }

    void MainEngine::updateTriggers()
    {
        auto& reg = Registry::get();
        for (const auto& t : lanes)
        {
            if (! t.alive || t.slot < 0) continue;
            std::vector<float> freqs;
            for (const auto& o : lanes)
                for (int i = 0; i < o.fix.numBands; ++i)
                {
                    const auto& b = o.fix.bands[i];
                    if (b.isDynamic() && b.isActive() && b.getTrigger() == t.uuid
                        && std::find (freqs.begin(), freqs.end(), b.triggerFreq) == freqs.end())
                        freqs.push_back (b.triggerFreq);
                }
            std::sort (freqs.begin(), freqs.end());
            auto& slot = reg.mem().slots[t.slot];
            for (int k = 0; k < kMaxTriggers; ++k)
            {
                const float f = k < (int) freqs.size() ? freqs[(size_t) k] : 0.0f;
                if (slot.triggerFreq[k].load() != f) slot.triggerFreq[k].store (f);
            }
        }
    }

    //==========================================================================
    void MainEngine::readMasterAudio()
    {
        const int ready = fifo.getNumReady();
        const auto skippedNow = skippedSamples.load();
        int64_t skipped = skippedNow - lastSkipped;
        lastSkipped = skippedNow;

        const auto& tools = SpectrumTools::get (kFftOrder);
        const int N = tools.size(), hop = N / 2;

        auto finishFrame = [&]
        {
            const double ms = frameSamples > 0 ? frameMs / (double) frameSamples : 0.0;
            std::array<double, kNumBands> p {};
            const bool silent = frameFfts == 0 || ms < 1.0e-9;
            if (! silent) for (int b = 0; b < kNumBands; ++b) p[(size_t) b] = framePow[(size_t) b] / frameFfts;
            onMasterFrame (blockTimeline.load(), ms, p, silent);
            framePow.fill (0.0); frameFfts = 0; frameMs = 0; frameSamples = 0;
        };

        if (ready > 0)
        {
            float* dst[2] = { pullBuf.getWritePointer (0), pullBuf.getWritePointer (1) };
            const int got = fifo.pull (dst, juce::jmin (ready, pullBuf.getNumSamples()));
            int start = 0;
            while (start < got)
            {
                const int len = (int) juce::jmin ((int64_t) (got - start), juce::jmax ((int64_t) 1, frameSamplesTarget - frameSamples));
                // loudness (K-weighted, per channel)
                for (int ch = 0; ch < 2; ++ch)
                {
                    const float* x = dst[ch] + start;
                    double sum = 0;
                    for (int i = 0; i < len; ++i)
                    {
                        const float y = kState[ch][1].process (kRlb, kState[ch][0].process (kPre, x[i]));
                        sum += (double) y * y;
                    }
                    frameMs += sum;
                }
                // spectrum (mono)
                float* mono = monoBuf.data();
                juce::FloatVectorOperations::copy (mono, dst[0] + start, len);
                juce::FloatVectorOperations::add (mono, dst[1] + start, len);
                juce::FloatVectorOperations::multiply (mono, 0.5f, len);
                int n = len;
                if (decimation >= 2) n = decA.process (mono, n, mono);
                if (decimation >= 4) n = decB.process (mono, n, mono);
                int i = 0;
                while (i < n)
                {
                    const int take = juce::jmin (N - fftFill, n - i);
                    std::memcpy (fftWindow.data() + fftFill, mono + i, sizeof (float) * (size_t) take);
                    fftFill += take; i += take;
                    if (fftFill == N)
                    {
                        std::array<double, kNumBands> p {};
                        tools.bandPowers (fftWindow.data(), analysisRate, p.data(), fftScratch.data());
                        for (int b = 0; b < kNumBands; ++b) framePow[(size_t) b] += p[(size_t) b];
                        ++frameFfts;
                        std::memmove (fftWindow.data(), fftWindow.data() + hop, sizeof (float) * (size_t) hop);  // 50% overlap
                        fftFill = hop;
                    }
                }
                frameSamples += len;
                start += len;
                if (frameSamples >= frameSamplesTarget) finishFrame();
            }
        }

        // silent stretches still move time forward
        while (skipped > 0 && playing.load())
        {
            const auto take = juce::jmin (skipped, frameSamplesTarget - frameSamples);
            frameSamples += take; skipped -= take;
            if (frameSamples >= frameSamplesTarget) finishFrame();
        }
    }

    void MainEngine::onMasterFrame (double timeSec, double ms, const std::array<double, kNumBands>& pow, bool silent)
    {
        ensureResponses();
        lastFrameWallMs = Registry::nowMs();
        ++framesAnalysed;
        if (silent) ++framesSkipped;

        auto& rf = recent[(size_t) recentPos];
        rf.timeSec = (float) timeSec;
        rf.masterMs = ms;
        rf.silent = silent;
        for (int b = 0; b < kNumBands; ++b) rf.masterDb[(size_t) b] = silent ? kMinDb : powerToDb (pow[(size_t) b]);
        rf.laneMask = 0;
        const auto now = Registry::nowMs();
        for (int l = 0; l < (int) lanes.size(); ++l)
        {
            const auto& lane = lanes[(size_t) l];
            const bool fresh = lane.alive && ! lane.latestSilent && now - lane.latestRecvMs < 700;
            if (fresh) rf.laneMask |= (1ull << l);
            for (int b = 0; b < kNumBands; ++b)
                rf.pre[(size_t) l][(size_t) b] = fresh ? quant (lane.latestPre[(size_t) b]) : 0;
        }
        recentPos = (recentPos + 1) % (int) recent.size();
        recentCount = std::min (recentCount + 1, (int) recent.size());

        // slowly-forgetting profile of what's been heard (used by matching)
        if (! silent && msToLufs (ms) > -60.0f)
        {
            const double decay = std::pow (0.5, 0.1 / kProfileHalfLife);
            for (int b = 0; b < kNumBands; ++b) profMaster[(size_t) b] = profMaster[(size_t) b] * decay + pow[(size_t) b];
            for (int l = 0; l < (int) lanes.size(); ++l)
            {
                const bool on = (rf.laneMask >> l) & 1u;
                const auto& resp = cachedResp[(size_t) l];
                BandArray add = resp.staticDb;
                if (resp.any)
                    for (const auto& d : resp.dynamic)
                        if (d.triggerLane >= 0 && ((rf.laneMask >> d.triggerLane) & 1u))
                        {
                            double tp = 0;
                            for (int b = std::max (0, d.triggerBand - 1); b <= std::min (kNumBands - 1, d.triggerBand + 1); ++b)
                                tp += dbToPower (lanes[(size_t) d.triggerLane].latestPre[(size_t) b]);
                            if (powerToDb (tp) > d.threshold)
                                for (int b = 0; b < kNumBands; ++b) add[(size_t) b] += d.fullDb[(size_t) b];
                        }
                for (int b = 0; b < kNumBands; ++b)
                {
                    const double p = on ? dbToPower (lanes[(size_t) l].latestPre[(size_t) b]) : 0.0;
                    profPre[(size_t) l][(size_t) b] = profPre[(size_t) l][(size_t) b] * decay + p;
                    profPost[(size_t) l][(size_t) b] = profPost[(size_t) l][(size_t) b] * decay + p * (resp.any ? dbToPower (add[(size_t) b]) : 1.0);
                }
            }
            profWeight = profWeight * decay + 1.0;
            heardSeconds += 0.1;
        }

        const auto slot = (int64_t) std::max (0.0, std::floor (timeSec * 10.0 + 0.5));
        writeHistory (slot, rf);

        if (capturing)
        {
            histCapture[(size_t) (slot % histCapacityValue)] = captureGen;
            captureSeconds += 0.1f;
        }

        ++framesSinceResults;
        playedSeconds += 0.1;
        matcher->onFrame (0.1);
    }

    void MainEngine::writeHistory (int64_t slot, const RecentFrame& rf)
    {
        const juce::ScopedLock hl (historyLock);
        const int idx = (int) (slot % histCapacityValue);
        histTag[(size_t) idx] = slot;
        histMasterMsArr[(size_t) idx] = (float) rf.masterMs;
        for (int b = 0; b < kNumBands; ++b) histMasterLevelArr[(size_t) idx * kNumBands + (size_t) b] = rf.silent ? 0 : quant (rf.masterDb[(size_t) b]);
        histCapture[(size_t) idx] = 0;

        const int n = (int) lanes.size();
        std::array<BandArray, kMaxLanes> post;
        for (int l = 0; l < n; ++l)
        {
            const bool on = (rf.laneMask >> l) & 1u;
            const auto& resp = cachedResp[(size_t) l];
            for (int b = 0; b < kNumBands; ++b)
                post[(size_t) l][(size_t) b] = on ? unquant (rf.pre[(size_t) l][(size_t) b]) + (resp.any ? resp.staticDb[(size_t) b] : 0.0f) : kMinDb;
        }

        std::array<std::array<uint8_t, kNumBands>, kMaxLanes> clash {};
        std::array<float, kMaxLanes> peak {};
        for (int l = 0; l < n; ++l)
        {
            peak[(size_t) l] = kMinDb;
            for (int b = 0; b < kNumBands; ++b) peak[(size_t) l] = std::max (peak[(size_t) l], post[(size_t) l][(size_t) b]);
        }
        auto counts = [&] (int l, float v) { return v > -70.0f && v > peak[(size_t) l] - 20.0f; };
        for (int b = 0; b < kNumBands; ++b)
        {
            float loudest = kMinDb;
            for (int l = 0; l < n; ++l) if (counts (l, post[(size_t) l][(size_t) b])) loudest = std::max (loudest, post[(size_t) l][(size_t) b]);
            if (loudest < -70.0f) continue;
            for (int x = 0; x < n; ++x)
            {
                const float vx = post[(size_t) x][(size_t) b];
                if (! counts (x, vx) || vx < loudest - 12.0f) continue;
                for (int y = x + 1; y < n; ++y)
                {
                    const float vy = post[(size_t) y][(size_t) b];
                    if (! counts (y, vy) || vy < loudest - 12.0f || std::abs (vx - vy) > 6.0f) continue;
                    const auto s = (uint8_t) std::clamp ((int) ((1.0f - std::abs (vx - vy) / 6.0f) * 255.0f), 1, 255);
                    clash[(size_t) x][(size_t) b] = std::max (clash[(size_t) x][(size_t) b], s);
                    clash[(size_t) y][(size_t) b] = std::max (clash[(size_t) y][(size_t) b], s);
                }
            }
        }

        for (int l = 0; l < n; ++l)
        {
            auto& lane = lanes[(size_t) l];
            const bool on = (rf.laneMask >> l) & 1u;
            if (lane.histLevel.empty())
            {
                if (! on) continue;
                lane.histLevel.assign ((size_t) histCapacityValue * kNumBands, 0);
                lane.histClash.assign ((size_t) histCapacityValue * kNumBands, 0);
            }
            auto* lv = lane.histLevel.data() + (size_t) idx * kNumBands;
            auto* cv = lane.histClash.data() + (size_t) idx * kNumBands;
            for (int b = 0; b < kNumBands; ++b)
            {
                lv[b] = on ? quant (post[(size_t) l][(size_t) b]) : 0;
                cv[b] = clash[(size_t) l][(size_t) b];
            }
        }
        histNewest = slot;
        historyCounter.fetch_add (1);
    }

    //==========================================================================
    void MainEngine::runReferenceJobs (double budgetMs)
    {
        const auto start = juce::Time::getMillisecondCounterHiRes();
        for (auto& slot : refs)
        {
            if (slot.job == nullptr) continue;
            auto& j = *slot.job;

            if (! j.opened)
            {
                j.opened = true;
                j.reader.reset (formats.createReaderFor (j.file));
                if (j.reader == nullptr || j.reader->lengthInSamples <= 0)
                {
                    slot.info.error = "Couldn't read this file. Try WAV, AIFF, FLAC or MP3.";
                    slot.info.progress = -1.0f;
                    slot.job.reset();
                    resultsDirty = true;
                    continue;
                }
                j.sr = j.reader->sampleRate > 0 ? j.reader->sampleRate : 44100.0;
                j.length = j.reader->lengthInSamples;
                j.channels = (int) juce::jlimit (1u, 2u, j.reader->numChannels);
                j.decim = j.sr >= 176400.0 ? 4 : (j.sr >= 88200.0 ? 2 : 1);
                j.aRate = j.sr / j.decim;
                j.pre = design::kPreFilter (j.sr); j.rlb = design::kRlbFilter (j.sr);
                j.chunk.setSize (2, 32768);
                j.mono.assign (32768, 0.0f);
                j.fftBuf.assign ((size_t) (1 << kFftOrder), 0.0f);
                j.scratch.assign ((size_t) (2 << kFftOrder), 0.0f);
                j.frameTarget = (int64_t) (j.sr * 0.1);
            }

            const auto& tools = SpectrumTools::get (kFftOrder);
            const int N = tools.size(), hop = N / 2;

            while (j.pos < j.length && juce::Time::getMillisecondCounterHiRes() - start < budgetMs)
            {
                const int len = (int) juce::jmin ((int64_t) 32768, j.length - j.pos, j.frameTarget - j.frameN);
                j.reader->read (&j.chunk, 0, len, j.pos, true, j.channels > 1);
                if (j.channels == 1) j.chunk.copyFrom (1, 0, j.chunk, 0, 0, len);
                j.pos += len;

                for (int ch = 0; ch < 2; ++ch)
                {
                    const float* x = j.chunk.getReadPointer (ch);
                    double sum = 0;
                    for (int i = 0; i < len; ++i)
                    {
                        const float y = j.st[ch][1].process (j.rlb, j.st[ch][0].process (j.pre, x[i]));
                        sum += (double) y * y;
                    }
                    j.ms += j.channels == 1 && ch == 1 ? 0.0 : sum;   // mono file: count one channel
                }

                float* mono = j.mono.data();
                juce::FloatVectorOperations::copy (mono, j.chunk.getReadPointer (0), len);
                juce::FloatVectorOperations::add (mono, j.chunk.getReadPointer (1), len);
                juce::FloatVectorOperations::multiply (mono, 0.5f, len);
                int n = len;
                if (j.decim >= 2) n = j.d1.process (mono, n, mono);
                if (j.decim >= 4) n = j.d2.process (mono, n, mono);
                int i = 0;
                while (i < n)
                {
                    const int take = juce::jmin (N - j.fill, n - i);
                    std::memcpy (j.fftBuf.data() + j.fill, mono + i, sizeof (float) * (size_t) take);
                    j.fill += take; i += take;
                    if (j.fill == N)
                    {
                        std::array<double, kNumBands> p {};
                        tools.bandPowers (j.fftBuf.data(), j.aRate, p.data(), j.scratch.data());
                        for (int b = 0; b < kNumBands; ++b) j.pow[(size_t) b] += p[(size_t) b];
                        ++j.ffts;
                        std::memmove (j.fftBuf.data(), j.fftBuf.data() + hop, sizeof (float) * (size_t) hop);
                        j.fill = hop;
                    }
                }

                j.frameN += len;
                if (j.frameN >= j.frameTarget || j.pos >= j.length)
                {
                    const double ms = j.ms / (double) std::max ((int64_t) 1, j.frameN);
                    j.loud.add100ms (ms);
                    j.stRing[(size_t) j.stp] = ms; j.stp = (j.stp + 1) % 30; j.stc = std::min (j.stc + 1, 30);
                    double st = 0; for (int k = 0; k < j.stc; ++k) st += j.stRing[(size_t) k];
                    st /= j.stc;
                    if (j.ffts > 0 && msToLufs (st) > -60.0f)  // skip silent intros/gaps
                    {
                        for (int b = 0; b < kNumBands; ++b) j.ltas[(size_t) b] += j.pow[(size_t) b] / j.ffts;
                        ++j.ltasFrames;
                    }
                    j.pow.fill (0.0); j.ffts = 0; j.ms = 0; j.frameN = 0;
                }
            }

            slot.info.progress = (float) ((double) j.pos / (double) std::max ((int64_t) 1, j.length)) * 0.999f;

            if (j.pos >= j.length)
            {
                if (j.ltasFrames == 0)
                {
                    slot.info.error = "This file seems to be silent.";
                    slot.info.progress = -1.0f;
                }
                else
                {
                    std::array<double, kNumBands> mean {};
                    for (int b = 0; b < kNumBands; ++b) mean[(size_t) b] = j.ltas[(size_t) b] / j.ltasFrames;
                    slot.curve = Curve::fromPowers (mean);
                    slot.info.lufs = j.loud.integratedLufs();
                    slot.info.ready = true;
                    slot.info.progress = 1.0f;
                    slot.info.error.clear();
                }
                slot.job.reset();   // the audio is never kept: only the curve
                resultsDirty = true;
            }
        }
    }

    bool MainEngine::getReferenceCurve (Curve& out) const
    {
        int n = 0;
        Curve sum;
        for (const auto& r : refs)
        {
            if (! r.info.ready || ! r.curve.valid) continue;
            for (int b = 0; b < kNumBands; ++b) sum.bandDb[(size_t) b] += r.curve.bandDb[(size_t) b];
            for (int s = 0; s < kNumSummary; ++s) sum.summaryDb[(size_t) s] += r.curve.summaryDb[(size_t) s];
            ++n;
        }
        if (n == 0) return false;
        for (auto& v : sum.bandDb) v /= (float) n;
        for (auto& v : sum.summaryDb) v /= (float) n;
        sum.valid = true;
        out = sum;
        return true;
    }

    //==========================================================================
    void MainEngine::computeResults()
    {
        framesSinceResults = 0;
        partialCounter = 0;
        resultsDirty = false;
        ensureResponses();

        auto r = std::make_unique<MainResults>();
        for (int i = 0; i < 3; ++i) r->refs[(size_t) i] = refs[(size_t) i].info;
        Curve ref;
        r->hasReference = getReferenceCurve (ref);
        r->reference = ref;
        {
            float lsum = 0; int ln = 0;
            for (const auto& s : refs) if (s.info.ready) { lsum += s.info.lufs; ++ln; }
            r->refLufs = ln > 0 ? lsum / ln : -120.0f;
        }

        // Which frames: the live 10 s window, or the captured song (or one section of it)
        std::unique_ptr<FrameSource> src;
        const int n = (int) lanes.size();
        if (! liveMode && hasCapture)
        {
            std::vector<int64_t> slots;
            double from = -1e9, to = 1e9;
            if (selectedSection >= 0 && selectedSection < (int) markers.size())
            {
                from = markers[(size_t) selectedSection].timeSec;
                to = selectedSection + 1 < (int) markers.size() ? markers[(size_t) selectedSection + 1].timeSec : 1e9;
            }
            {
                const juce::ScopedLock hl (historyLock);
                for (int idx = 0; idx < histCapacityValue; ++idx)
                    if (histCapture[(size_t) idx] == captureGen && histTag[(size_t) idx] >= 0)
                    {
                        const double t = histTag[(size_t) idx] * 0.1;
                        if (t >= from - 0.01 && t < to) slots.push_back (histTag[(size_t) idx]);
                    }
            }
            std::sort (slots.begin(), slots.end());
            src = std::make_unique<HistorySource> (*this, std::move (slots), n);
        }
        else
        {
            src = std::make_unique<RecentSource> (*this, kLiveFrames, cachedResp, n);
        }

        auto core = analyseFrames (*src, lanes, markers);

        // refine instrument guesses from the spectrum where the name didn't say
        for (int l = 0; l < n && l < (int) core.avgDb.size(); ++l)
            lanes[(size_t) l].kind = refineFromSpectrum (lanes[(size_t) l].nameKind, core.avgDb[(size_t) l]);

        r->mixValid = core.valid;
        r->mix = core.mix;
        r->mixLufs = core.lufs;
        if (core.valid && r->hasReference)
        {
            const auto cmp = compareCurves (core.mix, ref);
            r->diff = cmp.summary;
            r->bandDiff = cmp.band;
            // draw the mix lined up with the reference the same way it's compared
            for (auto& v : r->mix.bandDb) v -= cmp.offset;
            for (auto& v : r->mix.summaryDb) v -= cmp.offset;
        }
        r->hasMixBefore = matcher->hasStartCurve() && r->hasReference;
        if (r->hasMixBefore)
        {
            r->mixBefore = matcher->getStartCurve();
            const auto cmp = compareCurves (r->mixBefore, ref);
            for (auto& v : r->mixBefore.bandDb) v -= cmp.offset;
        }

        int alive = 0;
        const auto changed = matcher->getChangedLanes();
        for (int l = 0; l < n; ++l)
        {
            const auto& lane = lanes[(size_t) l];
            TrackSummary t;
            t.uuid = lane.uuid; t.name = lane.name; t.colour = lane.colour; t.kind = lane.kind;
            t.alive = lane.alive; t.bypassed = lane.bypassed; t.fix = lane.fix;
            if (l < (int) core.share.size()) { t.share = core.share[(size_t) l]; t.bandShare = core.bandShare[(size_t) l]; t.avgDb = core.avgDb[(size_t) l]; }
            t.changedLastRound = std::find (changed.begin(), changed.end(), l) != changed.end();
            if (lane.alive) ++alive;
            r->tracks.push_back (t);
        }
        r->numAliveTracks = alive;
        r->clashes = core.clashes;

        FindingsInput in;
        in.core = &core;
        in.reference = r->hasReference ? &r->reference : nullptr;
        in.lanes = &lanes;
        in.includeOptional = includeOptional;
        in.startExcess = matcher->getStartExcess();
        in.numAlive = alive;
        buildFindings (in, r->verdicts, r->plan);

        // capture mode: problems from the previous capture that have gone
        if (captureJustFinished)
        {
            captureJustFinished = false;
            fixedVerdicts.clear();
            juce::StringArray nowIds;
            for (const auto& v : r->verdicts) nowIds.add (v.id);
            for (int i = 0; i < previousCaptureIds.size(); ++i)
                if (! nowIds.contains (previousCaptureIds[i]) && ! previousCaptureIds[i].startsWith ("hint") && previousCaptureIds[i] != "balanced")
                {
                    Verdict v; v.id = "fixed:" + previousCaptureIds[i]; v.isFixed = true; v.score = -3;
                    v.text = "Fixed: " + previousCaptureVerdicts[i];
                    fixedVerdicts.push_back (v);
                }
            previousCaptureIds = nowIds;
            previousCaptureVerdicts.clear();
            for (const auto& v : r->verdicts) previousCaptureVerdicts.add (v.text);
        }
        if (! liveMode) for (const auto& v : fixedVerdicts) r->verdicts.push_back (v);

        // the buttons
        r->match = matcher->getStatus();
        const bool heard = matcher->heardEnough();
        bool anythingToFix = false;
        for (const auto& p : r->plan) if (! p.moves.empty() && (! p.optional || includeOptional)) anythingToFix = true;

        if (r->match.running && r->match.kind == MatchKind::eq) { r->canApply = true; }
        else if (alive == 0)       r->applyReason = "Put MaskMap on your tracks in Send mode so it can adjust them.";
        else if (! heard)          r->applyReason = "Press play so MaskMap can hear the song.";
        else if (! anythingToFix)  r->applyReason = "Nothing to fix. Your mix is in good shape.";
        else                       r->canApply = true;

        bool tonalOff = false;
        for (auto d : r->diff) tonalOff = tonalOff || std::abs (d) > kBalancedDb;
        if (r->match.running && r->match.kind == MatchKind::volume) { r->canBalance = true; }
        else if (! r->hasReference) r->balanceReason = "Load a reference track first (Reference Check tab).";
        else if (alive == 0)        r->balanceReason = "Put MaskMap on your tracks in Send mode so it can adjust them.";
        else if (! heard)           r->balanceReason = "Press play so MaskMap can hear the song.";
        else if (! tonalOff)        r->balanceReason = "Your balance already matches the reference.";
        else                        r->canBalance = true;

        if (alive == 0) r->hint = phrases::noSendsHint();

        r->liveMode = liveMode; r->capturing = capturing; r->hasCapture = hasCapture;
        r->captureSeconds = captureSeconds;
        r->markers = markers; r->selectedSection = selectedSection;
        r->timelineSec = blockTimeline.load();
        r->playing = playing.load();
        r->compareBefore = compareBefore;
        r->eco = eco; r->includeOptional = includeOptional;
        r->framesAnalysed = framesAnalysed.load(); r->framesSkipped = framesSkipped.load();
        r->analysisMsPerSecond = analysisMsPerSecond;

        publish (std::move (r));
    }

    void MainEngine::publish (std::unique_ptr<MainResults> r)
    {
        r->version = ++publishCounter;
        std::shared_ptr<const MainResults> p (std::move (r));
        {
            const juce::SpinLock::ScopedLockType sl (resultsLock);
            results = std::move (p);
        }
        if (host.resultsChanged) host.resultsChanged();
    }

    std::shared_ptr<const MainResults> MainEngine::getResults() const
    {
        const juce::SpinLock::ScopedLockType sl (resultsLock);
        return results;
    }

    void MainEngine::forceResultsUpdate()
    {
        const juce::ScopedLock sl (engineLock);
        computeResults();
    }

    double MainEngine::getPlayedSeconds() const { return playedSeconds; }

    //==========================================================================
    // Commands
    void MainEngine::loadReference (int slot, const juce::File& file)
    {
        if (slot < 0 || slot >= 3) return;
        const juce::ScopedLock sl (engineLock);
        auto& r = refs[(size_t) slot];
        r.job = std::make_unique<RefJob>();
        r.job->file = file;
        r.info = RefInfo();
        r.info.name = file.getFileNameWithoutExtension();
        r.info.progress = 0.0f;
        r.curve = Curve();
        resultsDirty = true;
    }

    void MainEngine::removeReference (int slot)
    {
        if (slot < 0 || slot >= 3) return;
        const juce::ScopedLock sl (engineLock);
        refs[(size_t) slot] = RefSlot();
        refs[(size_t) slot].info.progress = -1.0f;
        resultsDirty = true;
    }

    void MainEngine::setLiveMode (bool live) { const juce::ScopedLock sl (engineLock); liveMode = live; resultsDirty = true; }

    void MainEngine::startCapture()
    {
        const juce::ScopedLock sl (engineLock);
        if (capturing) return;
        ++captureGen;
        if (captureGen == 0) captureGen = 1;
        capturing = true;
        captureSeconds = 0;
        liveMode = false;
        resultsDirty = true;
    }

    void MainEngine::stopCapture()
    {
        const juce::ScopedLock sl (engineLock);
        if (! capturing) return;
        capturing = false;
        hasCapture = captureSeconds > 0.5f;
        captureJustFinished = hasCapture;
        resultsDirty = true;
    }

    void MainEngine::addMarker (const juce::String& name)
    {
        const juce::ScopedLock sl (engineLock);
        Marker m; m.timeSec = std::max (0.0, blockTimeline.load()); m.name = name.isNotEmpty() ? name : juce::String ("Section");
        markers.push_back (m);
        std::sort (markers.begin(), markers.end(), [] (const Marker& a, const Marker& b) { return a.timeSec < b.timeSec; });
        resultsDirty = true;
    }

    void MainEngine::renameMarker (int i, const juce::String& name)
    {
        const juce::ScopedLock sl (engineLock);
        if (i < 0 || i >= (int) markers.size()) return;
        markers[(size_t) i].name = name;
        markers[(size_t) i].suggested = false;
        resultsDirty = true;
    }

    void MainEngine::removeMarker (int i)
    {
        const juce::ScopedLock sl (engineLock);
        if (i < 0 || i >= (int) markers.size()) return;
        markers.erase (markers.begin() + i);
        if (selectedSection >= (int) markers.size()) selectedSection = -1;
        resultsDirty = true;
    }

    void MainEngine::selectSection (int i) { const juce::ScopedLock sl (engineLock); selectedSection = i; resultsDirty = true; }

    void MainEngine::suggestSections()
    {
        const juce::ScopedLock sl (engineLock);
        // Per-second loudness over the captured song (or whatever history exists)
        std::map<int64_t, std::pair<double, int>> perSecond;
        {
            const juce::ScopedLock hl (historyLock);
            for (int idx = 0; idx < histCapacityValue; ++idx)
            {
                if (histTag[(size_t) idx] < 0) continue;
                if (hasCapture && histCapture[(size_t) idx] != captureGen) continue;
                auto& e = perSecond[histTag[(size_t) idx] / 10];
                e.first += histMasterMsArr[(size_t) idx]; e.second++;
            }
        }
        if (perSecond.size() < 20) return;

        std::vector<std::pair<int64_t, float>> sec;
        for (auto& [s, e] : perSecond) sec.emplace_back (s, msToLufs (e.first / std::max (1, e.second)));

        std::vector<std::pair<int64_t, float>> cands;
        for (size_t i = 8; i + 8 < sec.size(); ++i)
        {
            double a = 0, b = 0;
            for (size_t k = i - 8; k < i; ++k) a += sec[k].second;
            for (size_t k = i; k < i + 8; ++k) b += sec[k].second;
            const float d = (float) std::abs (b / 8 - a / 8);
            if (d >= 3.0f) cands.emplace_back (sec[i].first, d);
        }
        // keep local maxima at least 8 s apart
        std::sort (cands.begin(), cands.end(), [] (auto x, auto y) { return x.second > y.second; });
        std::vector<int64_t> picked;
        for (auto& [t, d] : cands)
        {
            bool near = false;
            for (auto p : picked) near = near || std::abs (p - t) < 8;
            for (auto& m : markers) near = near || std::abs (m.timeSec - (double) t) < 4.0;
            if (! near) picked.push_back (t);
            if (picked.size() >= 12) break;
        }
        std::sort (picked.begin(), picked.end());
        int letter = 0;
        for (auto t : picked)
        {
            Marker m; m.timeSec = (double) t; m.suggested = true;
            m.name = "Section " + juce::String::charToString ((juce::juce_wchar) ('A' + (letter++ % 26)));
            markers.push_back (m);
        }
        std::sort (markers.begin(), markers.end(), [] (const Marker& a, const Marker& b) { return a.timeSec < b.timeSec; });
        resultsDirty = true;
    }

    void MainEngine::startMatching (MatchKind kind)
    {
        const juce::ScopedLock sl (engineLock);
        if (compareBefore) { compareBefore = false; Registry::get().setCompare (false, 0.0f); }
        matcher->start (kind);
        resultsDirty = true;
    }

    void MainEngine::stopMatching()
    {
        const juce::ScopedLock sl (engineLock);
        matcher->stop ("Stopped. The changes so far are kept. Use Undo to remove them.");
        resultsDirty = true;
    }

    void MainEngine::undo (MatchKind kind)
    {
        const juce::ScopedLock sl (engineLock);
        matcher->undo (kind);
        resultsDirty = true;
    }

    void MainEngine::backOneRound()
    {
        const juce::ScopedLock sl (engineLock);
        matcher->backOneRound();
        resultsDirty = true;
    }

    void MainEngine::setCompareBefore (bool before)
    {
        const juce::ScopedLock sl (engineLock);
        compareBefore = before;
        Registry::get().setCompare (before, before ? matcher->compareGainDb() : 0.0f);
        resultsDirty = true;
    }

    void MainEngine::setEco (bool on)              { const juce::ScopedLock sl (engineLock); eco = on; Registry::get().setEcoMode (on); resultsDirty = true; }
    void MainEngine::setIncludeOptional (bool on)  { const juce::ScopedLock sl (engineLock); includeOptional = on; resultsDirty = true; }

    //==========================================================================
    juce::ValueTree MainEngine::getState() const
    {
        const juce::ScopedLock sl (engineLock);
        juce::ValueTree t ("Main");
        t.setProperty ("eco", eco, nullptr);
        t.setProperty ("includeOptional", includeOptional, nullptr);
        t.setProperty ("liveMode", liveMode, nullptr);

        juce::ValueTree rt ("References");
        for (int i = 0; i < 3; ++i)
        {
            const auto& r = refs[(size_t) i];
            if (! r.info.ready) continue;
            juce::ValueTree c ("Reference");
            c.setProperty ("slot", i, nullptr);
            c.setProperty ("name", r.info.name, nullptr);
            c.setProperty ("lufs", r.info.lufs, nullptr);
            juce::StringArray bands, summ;
            for (auto v : r.curve.bandDb) bands.add (juce::String (v, 2));
            for (auto v : r.curve.summaryDb) summ.add (juce::String (v, 2));
            c.setProperty ("bands", bands.joinIntoString (" "), nullptr);
            c.setProperty ("summary", summ.joinIntoString (" "), nullptr);
            rt.appendChild (c, nullptr);
        }
        t.appendChild (rt, nullptr);

        juce::ValueTree mt ("Markers");
        for (const auto& m : markers)
        {
            juce::ValueTree c ("Marker");
            c.setProperty ("time", m.timeSec, nullptr);
            c.setProperty ("name", m.name, nullptr);
            c.setProperty ("suggested", m.suggested, nullptr);
            mt.appendChild (c, nullptr);
        }
        t.appendChild (mt, nullptr);
        return t;
    }

    void MainEngine::setState (const juce::ValueTree& t)
    {
        if (! t.isValid()) return;
        const juce::ScopedLock sl (engineLock);
        eco = (bool) t.getProperty ("eco", true);
        includeOptional = (bool) t.getProperty ("includeOptional", false);
        liveMode = (bool) t.getProperty ("liveMode", true);

        for (auto& r : refs) { r = RefSlot(); r.info.progress = -1.0f; }
        const auto rt = t.getChildWithName ("References");
        for (int i = 0; i < rt.getNumChildren(); ++i)
        {
            const auto c = rt.getChild (i);
            const int slot = juce::jlimit (0, 2, (int) c.getProperty ("slot", i));
            auto& r = refs[(size_t) slot];
            juce::StringArray bands, summ;
            bands.addTokens (c.getProperty ("bands").toString(), " ", "");
            summ.addTokens (c.getProperty ("summary").toString(), " ", "");
            if (bands.size() != kNumBands || summ.size() != kNumSummary) continue;
            for (int b = 0; b < kNumBands; ++b) r.curve.bandDb[(size_t) b] = bands[b].getFloatValue();
            for (int s = 0; s < kNumSummary; ++s) r.curve.summaryDb[(size_t) s] = summ[s].getFloatValue();
            r.curve.valid = true;
            r.info.name = c.getProperty ("name").toString();
            r.info.lufs = (float) c.getProperty ("lufs", -14.0f);
            r.info.ready = true;
            r.info.progress = 1.0f;
        }

        markers.clear();
        const auto mt = t.getChildWithName ("Markers");
        for (int i = 0; i < mt.getNumChildren(); ++i)
        {
            const auto c = mt.getChild (i);
            Marker m; m.timeSec = (double) c.getProperty ("time", 0.0); m.name = c.getProperty ("name").toString(); m.suggested = (bool) c.getProperty ("suggested", false);
            markers.push_back (m);
        }
        resultsDirty = true;
    }

    //==========================================================================
    int MainEngine::HistoryAccess::capacity() const { return e.histCapacityValue; }
    int64_t MainEngine::HistoryAccess::newestSlot() const { return e.histNewest; }

    bool MainEngine::HistoryAccess::hasSlot (int64_t slot) const
    {
        if (slot < 0 || e.histTag.empty()) return false;
        return e.histTag[(size_t) (slot % e.histCapacityValue)] == slot;
    }

    const uint8_t* MainEngine::HistoryAccess::level (int lane, int64_t slot) const
    {
        if (lane < 0 || lane >= (int) e.lanes.size() || ! hasSlot (slot)) return nullptr;
        const auto& l = e.lanes[(size_t) lane];
        if (l.histLevel.empty()) return nullptr;
        return l.histLevel.data() + (size_t) (slot % e.histCapacityValue) * kNumBands;
    }

    const uint8_t* MainEngine::HistoryAccess::clash (int lane, int64_t slot) const
    {
        if (lane < 0 || lane >= (int) e.lanes.size() || ! hasSlot (slot)) return nullptr;
        const auto& l = e.lanes[(size_t) lane];
        if (l.histClash.empty()) return nullptr;
        return l.histClash.data() + (size_t) (slot % e.histCapacityValue) * kNumBands;
    }

    bool MainEngine::HistoryAccess::laneHasData (int lane) const
    {
        return lane >= 0 && lane < (int) e.lanes.size() && ! e.lanes[(size_t) lane].histLevel.empty();
    }
}
