#include "MainEngine.h"
#include <set>

namespace mm
{
MainEngine::MainEngine (std::shared_ptr<Registry> r, Registry::Owner o)
    : juce::Thread ("MaskMap main analysis"), registry (std::move (r)), owner (o)
{
    for (auto& b : fifoBuf)
        b.assign ((size_t) kFifoSize, 0.0f);
    markerBuf.resize (1024);
    pendingMarkers.reserve (1024);
    for (auto& s : scratch)
        s.assign (8192, 0.0f);
    frameScratch.resize (512);
    if (! Registry::isManualMode())
        startThread (juce::Thread::Priority::low);
}

MainEngine::~MainEngine()
{
    stopThread (3000);
}

void MainEngine::pushAudio (const juce::AudioBuffer<float>& buffer, int n, double hostTime, bool fromHost, double sr) noexcept
{
    const int numCh = juce::jmin (2, buffer.getNumChannels());
    if (numCh <= 0 || n <= 0)
        return;
    if (fifo.getFreeSpace() < n || markerFifo.getFreeSpace() < 1)
        return;
    {
        const auto scope = markerFifo.write (1);
        markerBuf[(size_t) (scope.blockSize1 > 0 ? scope.startIndex1 : scope.startIndex2)] = { samplesWritten, hostTime, sr, numCh, fromHost };
    }
    const auto scope = fifo.write (n);
    for (int c = 0; c < 2; ++c)
    {
        const float* src = buffer.getReadPointer (juce::jmin (c, numCh - 1));
        if (scope.blockSize1 > 0) std::memcpy (fifoBuf[(size_t) c].data() + scope.startIndex1, src, sizeof (float) * (size_t) scope.blockSize1);
        if (scope.blockSize2 > 0) std::memcpy (fifoBuf[(size_t) c].data() + scope.startIndex2, src + scope.blockSize1, sizeof (float) * (size_t) scope.blockSize2);
    }
    samplesWritten += n;
    currentHostTime.store (hostTime, std::memory_order_relaxed);
}

void MainEngine::setReferences (const std::vector<Curve>& refs)
{
    {
        const juce::ScopedLock sl (settingsLock);
        references = refs;
    }
    settingsDirty = true;
}

void MainEngine::setMarkers (const std::vector<Marker>& m)
{
    {
        const juce::ScopedLock sl (settingsLock);
        markers = m;
    }
    settingsDirty = true;
}

void MainEngine::setLiveMode (bool live) { liveMode = live; settingsDirty = true; }

void MainEngine::startCapture()
{
    capturing = true;
    captureStartRequested = true;
    settingsDirty = true;
}

void MainEngine::stopCapture()
{
    if (! capturing.load())
        return;
    capturing = false;
    captureStopRequested = true;
    settingsDirty = true;
}

void MainEngine::clearDoneItems() { clearDoneRequested = true; settingsDirty = true; }

std::shared_ptr<const Snapshot> MainEngine::getSnapshot() const
{
    const juce::SpinLock::ScopedLockType sl (snapshotLock);
    return snapshot;
}

void MainEngine::withHistory (const std::function<void (const std::vector<TrackHistory>&)>& fn) const
{
    const juce::ScopedLock sl (historyLock);
    fn (history);
}

void MainEngine::run()
{
    while (! threadShouldExit())
    {
        runOnce();
        wait (20);
    }
}

void MainEngine::runOnce (bool forceSnapshot)
{
    drainAudio();
    drainSends();
    readRemote();
    const double now = juce::Time::getMillisecondCounterHiRes();
    const double sinceLast = now - lastSnapshotMs;

    // Normally 4x a second. If a snapshot gets expensive (long captures, many tracks) back off so it
    // never uses more than ~1/8 of a core, capped at 2 s between updates.
    const double interval = juce::jlimit (250.0, 2000.0, lastSnapshotCostMs * 8.0);
    const bool changed = newData || settingsDirty.load();
    // With nothing new (transport stopped, idle), refresh once a second so the live window still ages out.
    const bool due = changed ? sinceLast >= interval : sinceLast >= juce::jmax (1000.0, interval);

    if (forceSnapshot || due)
    {
        lastSnapshotMs = now;
        newData = false;
        settingsDirty = false;
        computeSnapshot();
        lastSnapshotCostMs = juce::Time::getMillisecondCounterHiRes() - now;
    }
}

void MainEngine::drainAudio()
{
    {
        const int n = markerFifo.getNumReady();
        if (n > 0)
        {
            const auto scope = markerFifo.read (n);
            for (int i = 0; i < scope.blockSize1; ++i) pendingMarkers.push_back (markerBuf[(size_t) (scope.startIndex1 + i)]);
            for (int i = 0; i < scope.blockSize2; ++i) pendingMarkers.push_back (markerBuf[(size_t) (scope.startIndex2 + i)]);
        }
    }

    if (captureStartRequested.exchange (false))
    {
        captureStartClock = analyser.isPrepared() ? analyser.getClock() : 0.0;
        captureEndClock = -1;
        captureStartMs = juce::Time::getMillisecondCounterHiRes();
        previousCaptureVerdicts = currentCaptureVerdicts;
    }

    for (;;)
    {
        const int ready = fifo.getNumReady();
        if (ready <= 0)
            break;
        while (pendingHead < pendingMarkers.size() && pendingMarkers[pendingHead].sampleIndex <= samplesRead)
            current = pendingMarkers[pendingHead++];
        if (current.sampleRate <= 0)
            current.sampleRate = 48000.0;
        if (! analyser.isPrepared() || std::abs (analyser.getSampleRate() - current.sampleRate) > 1.0)
        {
            analyser.prepare (current.sampleRate, 2);
            if (captureStartClock >= 0)
                captureStartClock = 0;
        }

        int todo = juce::jmin (ready, (int) scratch[0].size());
        if (pendingHead < pendingMarkers.size())
            todo = (int) juce::jmin ((juce::int64) todo, juce::jmax ((juce::int64) 1, pendingMarkers[pendingHead].sampleIndex - samplesRead));

        const auto scope = fifo.read (todo);
        for (int c = 0; c < 2; ++c)
        {
            if (scope.blockSize1 > 0) std::memcpy (scratch[(size_t) c].data(), fifoBuf[(size_t) c].data() + scope.startIndex1, sizeof (float) * (size_t) scope.blockSize1);
            if (scope.blockSize2 > 0) std::memcpy (scratch[(size_t) c].data() + scope.blockSize1, fifoBuf[(size_t) c].data() + scope.startIndex2, sizeof (float) * (size_t) scope.blockSize2);
        }
        const float* chans[2] = { scratch[0].data(), scratch[1].data() };
        const double t0 = current.hostTime + (double) (samplesRead - current.sampleIndex) / current.sampleRate;
        analyser.process (chans, current.numChannels, todo, t0);
        samplesRead += todo;
        newData = true;
    }
    if (pendingHead > 0)
    {
        pendingMarkers.erase (pendingMarkers.begin(), pendingMarkers.begin() + (std::ptrdiff_t) pendingHead);
        pendingHead = 0;
    }

    if (captureStopRequested.exchange (false))
    {
        captureEndClock = analyser.isPrepared() ? analyser.getClock() : 0.0;
        captureEndMs = juce::Time::getMillisecondCounterHiRes();
        captureJustStopped = true;
    }

    if (analyser.isPrepared())
    {
        const double clock = analyser.getClock();
        const bool keepCapture = captureStartClock >= 0 && ! liveMode.load();
        double pruneBefore = clock - kLiveSeconds - 3.0;
        if (keepCapture || capturing.load())
            pruneBefore = juce::jmin (pruneBefore, captureStartClock - 0.5);
        pruneBefore = juce::jmax (pruneBefore, clock - 20.0 * 60.0); // hard cap: 20 minutes
        analyser.pruneBeforeClock (pruneBefore);
    }
}

void MainEngine::drainSends()
{
    if (! registry->isMain (owner))
        return;
    const double now = juce::Time::getMillisecondCounterHiRes();
    const juce::ScopedLock cl (registry->consumerLock);
    auto sends = registry->getSends();
    const juce::ScopedLock hl (historyLock);

    // drop lanes whose Send went away
    const auto lanesBefore = history.size();
    history.erase (std::remove_if (history.begin(), history.end(), [&] (const TrackHistory& h)
    {
        if (h.remote)
            return false;
        return std::none_of (sends.begin(), sends.end(), [&] (auto& s) { return s->id == h.runtimeId; });
    }), history.end());
    if (history.size() != lanesBefore)
        newData = true;

    for (auto& s : sends)
    {
        auto it = std::find_if (history.begin(), history.end(), [&] (auto& h) { return ! h.remote && h.runtimeId == s->id; });
        if (it == history.end())
        {
            TrackHistory h;
            h.runtimeId = s->id;
            history.push_back (std::move (h));
            it = history.end() - 1;
        }
        const auto ident = s->getIdentity();
        it->persistentId = ident.persistentId;
        it->name = ident.name;
        it->colour = ident.colour;

        for (;;)
        {
            const int n = s->popFrames (frameScratch.data(), (int) frameScratch.size());
            if (n > 0)
                newData = true;
            for (int i = 0; i < n; ++i)
            {
                const auto& f = frameScratch[(size_t) i];
                const auto grid = (juce::int64) std::llround (f.time / kGridSeconds);
                it->frames[grid] = f.db;
                it->arrivals.push_back ({ now, grid });
                it->lastFrameMs = now;
            }
            if (n < (int) frameScratch.size())
                break;
        }
        while (it->frames.size() > 24000)
            it->frames.erase (it->frames.begin());
        while (it->arrivals.size() > 24000)
            it->arrivals.pop_front();
    }
}

void MainEngine::readRemote()
{
    if (Registry::isManualMode())
        return;
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (now - lastRemoteScan > 1000.0)
    {
        lastRemoteScan = now;
        remoteReader.rescan();
    }
    auto remote = remoteReader.read();
    const juce::ScopedLock hl (historyLock);
    for (auto& r : remote)
    {
        auto it = std::find_if (history.begin(), history.end(), [&] (auto& h) { return h.remote && h.persistentId == r.persistentId; });
        if (it == history.end())
        {
            TrackHistory h;
            h.remote = true;
            h.persistentId = r.persistentId;
            h.runtimeId = 0x80000000u | ((juce::uint32) r.persistentId.hashCode() & 0x7fffffffu);
            history.push_back (std::move (h));
            it = history.end() - 1;
        }
        it->name = r.name;
        it->colour = r.colour;
        if (r.frameCounter != it->lastRemoteCounter)
        {
            it->lastRemoteCounter = r.frameCounter;
            newData = true;
            const auto grid = (juce::int64) std::llround (r.frame.time / kGridSeconds);
            it->frames[grid] = r.frame.db;
            it->arrivals.push_back ({ now, grid });
            it->lastFrameMs = now;
        }
    }
    // drop remote lanes that went quiet for a long time
    history.erase (std::remove_if (history.begin(), history.end(), [&] (const TrackHistory& h)
    { return h.remote && now - h.lastFrameMs > 10000.0; }), history.end());
}

std::vector<Section> MainEngine::buildSections (const std::vector<Marker>& ms) const
{
    std::vector<Section> out;
    if (ms.empty())
        return out;
    auto sorted = ms;
    std::sort (sorted.begin(), sorted.end(), [] (auto& a, auto& b) { return a.time < b.time; });
    if (sorted.front().time > 1.0)
        out.push_back ({ 0.0, sorted.front().time, "Start" });
    for (size_t i = 0; i < sorted.size(); ++i)
        out.push_back ({ sorted[i].time, i + 1 < sorted.size() ? sorted[i + 1].time : 1.0e9, sorted[i].name });
    return out;
}

MainEngine::RecommendPlan MainEngine::planFor (const juce::String& trackKey, bool discardHandEdits) const
{
    RecommendPlan p;
    p.trackKey = trackKey;
    auto snap = getSnapshot();
    int idx = -1;
    for (int i = 0; i < (int) snap->tracks.size(); ++i)
        if (snap->tracks[(size_t) i].key == trackKey)
            idx = i;
    if (idx < 0)
    {
        p.reason = "This track isn't sending any audio right now.";
        return p;
    }
    const auto& track = snap->tracks[(size_t) idx];
    p.trackName = displayName (track);
    p.runtimeId = track.runtimeId;
    if (! snap->status[(size_t) idx].connected)
    {
        p.reason = "Not connected: this Send runs in a different process, so fixes can't be sent to it.";
        return p;
    }

    auto slot = registry->findSend (trackKey);
    if (slot == nullptr)
    {
        p.reason = "Not connected.";
        return p;
    }
    const auto published = slot->getPublished();
    p.handEdited = published.handEdited;

    EqSettings base = published.eq;
    if (discardHandEdits)
        for (auto& b : base.bands)
            if (! b.recommended)
                b = EqBand();

    bool anyMove = false;
    for (auto& f : snap->out.fixes)
        if (! f.done)
            for (auto& m : f.moves)
                anyMove |= m.track == idx;
    if (! anyMove)
    {
        p.reason = "Nothing to fix on " + p.trackName + " right now.";
        return p;
    }

    p.plan = FixEngine::planForTrack (snap->out.fixes, idx, snap->tracks, base);
    p.possible = true;
    // preview: only the bands that change
    EqSettings changed;
    int k = 0;
    for (auto& b : p.plan.bands)
    {
        bool existed = false;
        for (auto& ob : published.eq.bands)
            existed |= ob.isActive() && b.approxEquals (ob);
        if (b.isActive() && ! existed && k < kNumEqBands)
            changed.bands[(size_t) k++] = b;
    }
    p.preview = changed.isFlat() ? juce::String ("Already applied. Nothing new to change.") : changed.describe();
    if (changed.isFlat())
        p.possible = false, p.reason = "Already applied. Nothing new to change on " + p.trackName + ".";
    return p;
}

void MainEngine::markApplied (const juce::String& trackKey)
{
    {
        const juce::ScopedLock sl (settingsLock);
        appliedRequests.add (trackKey);
    }
    settingsDirty = true;
}

void MainEngine::computeSnapshot()
{
    auto snap = std::make_shared<Snapshot>();
    const double nowMs = juce::Time::getMillisecondCounterHiRes();
    snap->timestampMs = nowMs;

    std::vector<Curve> refs;
    std::vector<Marker> marks;
    juce::StringArray applied;
    {
        const juce::ScopedLock sl (settingsLock);
        refs = references;
        marks = markers;
        applied = appliedRequests;
        appliedRequests.clear();
    }

    const bool live = liveMode.load();
    snap->liveMode = live;
    snap->capturing = capturing.load();
    snap->haveCapture = captureStartClock >= 0 && captureEndClock >= 0;
    snap->currentHostTime = currentHostTime.load();

    snap->reference = Curve::average (refs);
    snap->hasReference = snap->reference.valid;

    // ---- which part of the material are we looking at?
    const double clockNow = analyser.isPrepared() ? analyser.getClock() : 0.0;
    double clockFrom = clockNow - kLiveSeconds, clockTo = clockNow + 1.0;
    double msFrom = nowMs - kLiveSeconds * 1000.0, msTo = nowMs + 1.0;
    bool haveRange = true;
    if (! live)
    {
        if (snap->capturing)
        {
            clockFrom = captureStartClock; msFrom = captureStartMs;
        }
        else if (snap->haveCapture)
        {
            clockFrom = captureStartClock; clockTo = captureEndClock;
            msFrom = captureStartMs; msTo = captureEndMs;
        }
        else
            haveRange = false;
        snap->captureSeconds = juce::jmax (0.0, (snap->capturing ? clockNow : clockTo) - clockFrom);
    }

    const TimeFilter clockFilter = [clockFrom, clockTo] (double c) { return c >= clockFrom && c <= clockTo; };
    if (haveRange && analyser.isPrepared())
    {
        snap->mix = computeCurve (analyser.frames, analyser.blocks, clockFilter);
        snap->integratedLufs = snap->mix.valid ? snap->mix.lufs : -200.0;
        double st = 0;
        int n = 0;
        for (auto it = analyser.blocks.rbegin(); it != analyser.blocks.rend() && n < 30; ++it, ++n)
            st += it->sumPower;
        snap->shortTermLufs = n > 0 ? LoudnessMeter::powerToLufs (st / n) : -200.0;
        if (! analyser.frames.empty())
        {
            double tmin = 1e12, tmax = -1e12;
            for (auto& f : analyser.frames)
                if (clockFilter (f.clock)) { tmin = juce::jmin (tmin, f.time); tmax = juce::jmax (tmax, f.time); }
            if (tmax > tmin) { snap->windowStart = tmin; snap->windowEnd = tmax; }
        }
    }

    if (snap->hasReference && snap->mix.valid)
    {
        snap->refSummary = summarise (snap->reference.db);
        snap->mixSummary = summarise (snap->mix.db);
        for (int s = 0; s < kNumSummaryBands; ++s)
            snap->diff[(size_t) s] = snap->mixSummary[(size_t) s] - snap->refSummary[(size_t) s];
        for (int b = 0; b < kNumBands; ++b)
            snap->bandDiff[(size_t) b] = snap->mix.db[(size_t) b] - snap->reference.db[(size_t) b];
    }

    // ---- Send data in the same window, aligned on the 50 ms grid
    std::vector<juce::String> keys;
    std::vector<std::vector<std::pair<juce::int64, BandArray>>> perTrack; // sorted by grid
    {
        const juce::ScopedLock hl (historyLock);
        for (auto& h : history)
        {
            std::set<juce::int64> grids;
            if (haveRange)
                for (auto a = h.arrivals.rbegin(); a != h.arrivals.rend() && a->first >= msFrom; ++a)
                    if (a->first <= msTo)
                        grids.insert (a->second);
            std::vector<std::pair<juce::int64, BandArray>> frames;
            for (auto g : grids)
            {
                auto f = h.frames.find (g);
                if (f != h.frames.end())
                    frames.push_back (*f);
            }
            if (frames.empty())
                continue;

            TrackInfo t;
            t.key = h.persistentId;
            t.runtimeId = h.runtimeId;
            t.name = h.name;
            t.colour = h.colour;
            t.connected = ! h.remote;
            std::array<double, kNumBands> acc {};
            for (auto& [g, db] : frames)
                for (int b = 0; b < kNumBands; ++b)
                    acc[(size_t) b] += dbToPower (db[(size_t) b]);
            for (int b = 0; b < kNumBands; ++b)
                t.avgDb[(size_t) b] = powerToDb (acc[(size_t) b] / (double) frames.size());
            t.instrument = classifyTrack (t.name, t.avgDb);
            snap->tracks.push_back (t);
            keys.push_back (h.persistentId);
            perTrack.push_back (std::move (frames));
        }
    }

    // status from the registry
    auto sends = registry->getSends();
    for (auto& t : snap->tracks)
    {
        TrackStatus st;
        st.connected = t.connected;
        for (auto& s : sends)
            if (s->id == t.runtimeId)
            {
                const auto p = s->getPublished();
                st.passthrough = p.passthrough;
                st.handEdited = p.handEdited;
                st.hasUndo = p.hasUndo;
                st.eqFlat = p.eq.isFlat();
                st.eqDescription = p.eq.describe();
            }
        snap->status.push_back (st);
    }

    // grid columns
    std::vector<juce::int64> allGrids;
    for (auto& v : perTrack)
        for (auto& [g, db] : v)
            allGrids.push_back (g);
    std::sort (allGrids.begin(), allGrids.end());
    allGrids.erase (std::unique (allGrids.begin(), allGrids.end()), allGrids.end());
    std::vector<GridColumn> columns;
    columns.reserve (allGrids.size());
    std::vector<size_t> cursor (perTrack.size(), 0);
    for (auto g : allGrids)
    {
        GridColumn col;
        col.index = g;
        col.time = (double) g * kGridSeconds;
        col.tracks.resize (perTrack.size(), nullptr);
        for (size_t t = 0; t < perTrack.size(); ++t)
        {
            auto& v = perTrack[t];
            while (cursor[t] < v.size() && v[cursor[t]].first < g)
                ++cursor[t];
            if (cursor[t] < v.size() && v[cursor[t]].first == g)
                col.tracks[t] = &v[cursor[t]].second;
        }
        columns.push_back (std::move (col));
    }

    // ---- sections (markers, or automatic from big loudness changes in a capture)
    snap->sections = buildSections (marks);
    if (snap->sections.empty() && ! live && snap->captureSeconds > 30.0 && analyser.isPrepared())
    {
        std::map<juce::int64, std::pair<double, int>> perSecond;
        for (auto& b : analyser.blocks)
            if (clockFilter (b.clock))
            {
                auto& e = perSecond[(juce::int64) std::floor (b.time)];
                e.first += b.meanPower;
                e.second++;
            }
        std::vector<std::pair<juce::int64, double>> lufs;
        for (auto& [sec, e] : perSecond)
            lufs.push_back ({ sec, LoudnessMeter::powerToLufs (e.first / e.second) });
        double lastBoundary = lufs.empty() ? 0.0 : (double) lufs.front().first;
        std::vector<double> boundaries { lastBoundary };
        for (size_t i = 4; i + 4 < lufs.size(); ++i)
        {
            double before = 0, after = 0;
            for (size_t k = i - 4; k < i; ++k) before += lufs[k].second;
            for (size_t k = i; k < i + 4; ++k) after += lufs[k].second;
            if (std::abs (after - before) / 4.0 > 6.0 && (double) lufs[i].first - lastBoundary >= 8.0)
            {
                lastBoundary = (double) lufs[i].first;
                boundaries.push_back (lastBoundary);
            }
        }
        if (boundaries.size() > 1)
            for (size_t i = 0; i < boundaries.size(); ++i)
                snap->sections.push_back ({ boundaries[i], i + 1 < boundaries.size() ? boundaries[i + 1] : 1.0e9,
                                            "Section " + juce::String ((int) i + 1) });
    }

    ClashParams params;
    params.gridSeconds = kGridSeconds;
    snap->regions = detectClashes (columns, keys, snap->sections, params);

    EngineInput in;
    in.tracks = snap->tracks;
    in.regions = snap->regions;
    in.hasReference = snap->hasReference;
    in.mixValid = snap->mix.valid;
    in.diff = snap->diff;
    in.bandDiff = snap->bandDiff;
    in.captureMode = ! live;
    snap->out = fixEngine.build (in);

    // ---- fix memory: tick items off when a problem goes away or drops after a Recommended fix
    if (clearDoneRequested.exchange (false))
        for (auto it = fixMemory.begin(); it != fixMemory.end();)
            it = it->second.done ? fixMemory.erase (it) : std::next (it);

    for (auto& key : applied)
        for (auto& f : snap->out.fixes)
            for (auto& m : f.moves)
                if (m.track >= 0 && snap->tracks[(size_t) m.track].key == key)
                    fixMemory[f.key].scoreAtApply = f.score;

    std::set<juce::String> present;
    for (auto& f : snap->out.fixes)
    {
        present.insert (f.key);
        auto& mem = fixMemory[f.key];
        if (mem.scoreAtApply > 0 && f.score <= 0.5 * mem.scoreAtApply)
            f.done = true;
        mem.last = f;
        mem.done = f.done;
    }
    for (auto& [key, mem] : fixMemory)
        if (! present.count (key) && ! mem.last.key.isEmpty())
        {
            auto copy = mem.last;
            copy.done = true;
            copy.moves.clear();
            copy.tracks.clear();
            mem.done = true;
            snap->out.fixes.push_back (copy);
        }
    // verdicts whose fix item is done count as fixed
    for (auto& v : snap->out.verdicts)
        for (auto& f : snap->out.fixes)
            if (f.key == v.fixKey && f.done)
                v.fixed = true;

    // ---- capture mode: problems from the previous capture that are gone are marked fixed
    if (! live && ! snap->capturing && snap->haveCapture)
    {
        currentCaptureVerdicts = snap->out.verdicts;
        for (auto& old : previousCaptureVerdicts)
        {
            if (old.positive || old.fixed)
                continue;
            const bool stillThere = std::any_of (snap->out.verdicts.begin(), snap->out.verdicts.end(), [&] (auto& v) { return v.key == old.key; });
            if (! stillThere)
            {
                auto copy = old;
                copy.fixed = true;
                copy.tracks.clear();
                copy.fixKey.clear();
                copy.score = -1;
                snap->out.verdicts.push_back (copy);
            }
        }
    }

    // ---- per-section results
    for (auto& s : snap->sections)
    {
        SectionResult r;
        r.section = s;
        if (haveRange && analyser.isPrepared())
            r.mix = computeCurve (analyser.frames, analyser.blocks, clockFilter,
                                  [s] (double t) { return t >= s.start && t < s.end; });
        if (! r.mix.valid)
            continue;
        EngineInput sin = in;
        if (snap->hasReference)
        {
            const auto ms = summarise (r.mix.db);
            for (int k = 0; k < kNumSummaryBands; ++k)
                sin.diff[(size_t) k] = r.diff[(size_t) k] = ms[(size_t) k] - snap->refSummary[(size_t) k];
            for (int b = 0; b < kNumBands; ++b)
                sin.bandDiff[(size_t) b] = r.mix.db[(size_t) b] - snap->reference.db[(size_t) b];
        }
        sin.mixValid = true;
        sin.regions.clear();
        for (auto& reg : snap->regions)
            if (reg.sections.contains (s.name))
                sin.regions.push_back (reg);
        r.out = sectionEngine.build (sin);
        snap->sectionResults.push_back (std::move (r));
    }

    const juce::SpinLock::ScopedLockType sl (snapshotLock);
    snapshot = snap;
}
} // namespace mm
