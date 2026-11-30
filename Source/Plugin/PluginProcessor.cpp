#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <thread>

namespace mm
{
MaskMapProcessor::MaskMapProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMS", params::createLayout()),
      registry (Registry::getInstance())
{
    raw.attach (apvts);
    persistentId = juce::Uuid().toString();
    for (auto& t : audioTriggers)
        t.store (nullptr);
    eq.prepare (48000.0, 512, 2);
    registry->addEqClient (this);
    enterSend();

    // Validation hook (used to run pluginval in each mode): MASKMAP_VALIDATE_MODE = "main" | "send-eq"
    const auto validateMode = juce::SystemStats::getEnvironmentVariable ("MASKMAP_VALIDATE_MODE", {});
    if (validateMode == "main")
        requestMode (Mode::Main);
    else if (validateMode == "send-eq")
    {
        EqSettings s;
        s.bands[0] = { true, BandType::Bell, 300.0f, -3.0f, 0.8f };
        s.bands[1] = { true, BandType::DynamicBell, 3000.0f, -4.0f, 1.5f, -40.0f };
        s.bands[2] = { true, BandType::LowCut, 30.0f, 0.0f, 0.707f };
        applyEqSettings (s, true);
        lastRecommended = s;
    }
    startTimerHz (15);
}

MaskMapProcessor::~MaskMapProcessor()
{
    stopTimer();
    registry->removeEqClient (this);
    if (getMode() == Mode::Main)
        leaveMain();
    else
        leaveSend();
    remoteWriter.close();
}

// ============================================================================ audio
void MaskMapProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;
    eq.prepare (sampleRate, juce::jmax (512, samplesPerBlock), juce::jmax (getTotalNumInputChannels(), getTotalNumOutputChannels()));
    EqSettings s;
    raw.read (s);
    std::array<const TriggerLevels*, kNumEqBands> trig {};
    for (int i = 0; i < kNumEqBands; ++i)
        trig[(size_t) i] = audioTriggers[(size_t) i].load();
    eq.setImmediate (EqProcessor::makeSnapshot (s, sampleRate, trig));
    raw.snapshotValues (nonRealtimeValues);
    fallbackSamples = 0;
}

void MaskMapProcessor::releaseResources() {}

bool MaskMapProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet(), out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    return in == out;
}

void MaskMapProcessor::processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&)
{
    if (auto* s = slotForAudio.load())
        s->hostBypassed.store (true, std::memory_order_relaxed);
}

void MaskMapProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    for (auto i = getTotalNumInputChannels(); i < getTotalNumOutputChannels(); ++i)
        buffer.clear (i, 0, n);
    if (n <= 0)
        return;

    const double sr = getSampleRate() > 0 ? getSampleRate() : 48000.0;
    bool playing = true, fromHost = false;
    double hostTime = (double) fallbackSamples / sr;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            playing = pos->getIsPlaying() || ! pos->getTimeInSamples().hasValue();
            if (auto t = pos->getTimeInSeconds()) { hostTime = *t; fromHost = true; }
            else if (auto ts = pos->getTimeInSamples()) { hostTime = (double) *ts / sr; fromHost = true; }
        }
    fallbackSamples += n;

    const int numCh = juce::jmin (buffer.getNumChannels(), juce::jmax (1, getTotalNumInputChannels()));

    if (getMode() == Mode::Main)
    {
        eq.process (buffer, n, true); // Main never processes audio (only finishes a fade-out after a switch)
        audioUsingEngine.store (true);
        if (auto* e = engineForAudio.load())
            if (playing)
                e->pushAudio (buffer, n, hostTime, fromHost, sr);
        audioUsingEngine.store (false);
    }
    else
    {
        if (isNonRealtime())
        {
            // offline render: keep automation sample-accurate-ish by recomputing inline (no allocation)
            std::array<float, kNumEqBands * 6 + 1> vals;
            raw.snapshotValues (vals);
            if (vals != nonRealtimeValues)
            {
                nonRealtimeValues = vals;
                EqSettings s;
                raw.read (s);
                std::array<const TriggerLevels*, kNumEqBands> trig {};
                for (int i = 0; i < kNumEqBands; ++i)
                    trig[(size_t) i] = audioTriggers[(size_t) i].load();
                eq.setImmediate (EqProcessor::makeSnapshot (s, sr, trig));
            }
        }

        audioUsingSlot.store (true);
        auto* s = slotForAudio.load();
        if (s != nullptr)
        {
            s->hostBypassed.store (false, std::memory_order_relaxed);
            if (s->triggerWanted.load (std::memory_order_relaxed))
                s->updateTriggerLevels (buffer.getArrayOfReadPointers(), numCh, n, sr); // pre-EQ trigger level
        }

        eq.process (buffer, n, raw.readPassthrough());

        if (s != nullptr && playing && (registry->mainPresent.load (std::memory_order_relaxed) || editorOpen.load() || remoteMode.load()))
            s->pushAudio (buffer.getArrayOfReadPointers(), numCh, n, hostTime, fromHost, sr); // post-EQ analysis
        audioUsingSlot.store (false);
    }

    float peak = 0;
    for (int c = 0; c < numCh; ++c)
        peak = juce::jmax (peak, buffer.getMagnitude (c, 0, n));
    const float db = juce::Decibels::gainToDecibels (peak, -100.0f);
    const float old = meterDb.load (std::memory_order_relaxed);
    meterDb.store (db > old ? db : juce::jmax (db, old - 1.5f), std::memory_order_relaxed);
}

// ============================================================================ EQ worker
void MaskMapProcessor::updateEqCoefficients()
{
    if (getMode() == Mode::Main)
        return;
    EqSettings s;
    raw.read (s);
    std::array<juce::String, kNumEqBands> trigIds;
    {
        const juce::SpinLock::ScopedLockType sl (metaLock);
        for (int i = 0; i < kNumEqBands; ++i)
            trigIds[(size_t) i] = meta[(size_t) i].triggerId;
    }
    for (int i = 0; i < kNumEqBands; ++i)
        s.bands[(size_t) i].triggerId = trigIds[(size_t) i];

    const double sr = currentSampleRate.load();
    const double now = juce::Time::getMillisecondCounterHiRes();
    const bool refreshTriggers = now - lastTriggerRefreshMs > 250.0;

    bool changed = ! workerHasPublished || sr != lastWorkerRate;
    for (int i = 0; i < kNumEqBands && ! changed; ++i)
    {
        const auto& a = s.bands[(size_t) i];
        const auto& b = lastWorkerSettings.bands[(size_t) i];
        changed = a.on != b.on || a.type != b.type || a.freq != b.freq || a.gain != b.gain || a.q != b.q
                  || a.threshold != b.threshold || a.triggerId != b.triggerId;
    }

    if (! changed && ! refreshTriggers)
        return;

    std::array<const TriggerLevels*, kNumEqBands> trig {};
    for (int i = 0; i < kNumEqBands; ++i)
    {
        const auto& b = s.bands[(size_t) i];
        if (b.type != BandType::DynamicBell || ! b.isActive() || b.triggerId.isEmpty())
            continue;
        if (auto other = registry->findSend (b.triggerId))
        {
            other->triggerWanted = true;
            if (std::find (triggerKeepAlive.begin(), triggerKeepAlive.end(), other->trigger) == triggerKeepAlive.end())
                triggerKeepAlive.push_back (other->trigger); // keep alive: the audio thread may still read it
            trig[(size_t) i] = other->trigger.get();
        }
    }
    if (refreshTriggers)
        lastTriggerRefreshMs = now;

    bool trigChanged = false;
    for (int i = 0; i < kNumEqBands; ++i)
        trigChanged |= audioTriggers[(size_t) i].load() != trig[(size_t) i];

    if (changed || trigChanged)
    {
        for (int i = 0; i < kNumEqBands; ++i)
            audioTriggers[(size_t) i].store (trig[(size_t) i]);
        eq.publish (EqProcessor::makeSnapshot (s, sr, trig));
        lastWorkerSettings = s;
        lastWorkerRate = sr;
        workerHasPublished = true;
    }
}

// ============================================================================ mode switching
void MaskMapProcessor::enterSend()
{
    slot = registry->addSend();
    ensureUniquePersistentId();
    publishSendState();
    slotForAudio.store (slot.get());
    mode.store ((int) Mode::Send);
}

void MaskMapProcessor::leaveSend()
{
    slotForAudio.store (nullptr);
    while (audioUsingSlot.load())
        std::this_thread::yield();
    if (slot != nullptr)
        registry->removeSend (slot->id);
    slot.reset();
    remoteWriter.close();
    remoteMode = false;
}

void MaskMapProcessor::enterMain()
{
    mainEngine = std::make_unique<MainEngine> (registry, this);
    {
        const juce::ScopedLock sl (mainStateLock);
        std::vector<Curve> curves;
        for (auto& r : references)
            curves.push_back (r.curve);
        mainEngine->setReferences (curves);
        mainEngine->setMarkers (markers);
    }
    mainEngine->setLiveMode (liveMode.load());
    engineForAudio.store (mainEngine.get());
    mode.store ((int) Mode::Main);
    if (! Registry::isManualMode())
        ipc::writeMainHeartbeat();
}

void MaskMapProcessor::leaveMain()
{
    engineForAudio.store (nullptr);
    while (audioUsingEngine.load())
        std::this_thread::yield();
    mainEngine.reset();
    registry->releaseMain (this);
    if (! Registry::isManualMode())
        ipc::removeMainHeartbeat();
}

MaskMapProcessor::ModeResult MaskMapProcessor::requestMode (Mode m)
{
    if (m == getMode())
        return ModeResult::Done;
    if (m == Mode::Main)
    {
        if (! registry->tryClaimMain (this))
            return ModeResult::MainAlreadyExists;
        leaveSend();
        enterMain();
    }
    else
    {
        leaveMain();
        enterSend();
    }
    ++modeChangeCounter;
    updateHostDisplay();
    return ModeResult::Done;
}

void MaskMapProcessor::takeOverAsMain()
{
    if (getMode() == Mode::Main)
        return;
    registry->forceClaimMain (this);
    leaveSend();
    enterMain();
    ++modeChangeCounter;
    updateHostDisplay();
}

void MaskMapProcessor::applyModeFromState (Mode requested)
{
    if (requested == getMode())
        return;
    if (requestMode (requested) == ModeResult::MainAlreadyExists)
        notice = "Another MaskMap was already the Main, so this one was switched to Send.";
}

juce::String MaskMapProcessor::takeNotice()
{
    auto n = notice;
    notice.clear();
    return n;
}

// ============================================================================ Send side
MaskMapProcessor::Connection MaskMapProcessor::getConnection() const
{
    if (registry->hasMain())
        return Connection::Connected;
    return foreignMain ? Connection::NotConnected : Connection::NoMain;
}

juce::String MaskMapProcessor::getTrackName() const
{
    const juce::SpinLock::ScopedLockType sl (nameLock);
    if (userName.isNotEmpty()) return userName;
    if (hostName.isNotEmpty()) return hostName;
    return slot != nullptr ? "Track " + juce::String (slot->id) : juce::String ("MaskMap");
}

juce::String MaskMapProcessor::getHostTrackName() const
{
    const juce::SpinLock::ScopedLockType sl (nameLock);
    return hostName;
}

juce::String MaskMapProcessor::getUserTrackName() const
{
    const juce::SpinLock::ScopedLockType sl (nameLock);
    return userName;
}

void MaskMapProcessor::setUserTrackName (const juce::String& n)
{
    {
        const juce::SpinLock::ScopedLockType sl (nameLock);
        userName = n.trim();
    }
    publishSendState();
}

juce::Colour MaskMapProcessor::getTrackColour() const
{
    const juce::SpinLock::ScopedLockType sl (nameLock);
    if (haveHostColour)
        return hostColour;
    // stable pleasant colour from the id
    const auto h = (float) ((juce::uint32) persistentId.hashCode() % 360u) / 360.0f;
    return juce::Colour::fromHSV (h, 0.55f, 0.85f, 1.0f);
}

bool MaskMapProcessor::hasHostColour() const
{
    const juce::SpinLock::ScopedLockType sl (nameLock);
    return haveHostColour;
}

juce::String MaskMapProcessor::getPersistentId() const
{
    const juce::SpinLock::ScopedLockType sl (nameLock);
    return persistentId;
}

void MaskMapProcessor::updateTrackProperties (const TrackProperties& p)
{
    {
        const juce::SpinLock::ScopedLockType sl (nameLock);
        hostName = p.name.value_or (juce::String()).trim();
        haveHostColour = p.colour.has_value();
        if (p.colour.has_value())
            hostColour = p.colour->withAlpha (1.0f);
    }
    if (juce::MessageManager::existsAndIsCurrentThread())
        publishSendState();
}

BandArray MaskMapProcessor::getLiveSpectrum() const
{
    if (slot != nullptr && juce::Time::getMillisecondCounterHiRes() - slot->getLastFrameMs() < 500.0)
        return slot->getLatestFrame().db;
    BandArray silent;
    silent.fill (kSilenceDb);
    return silent;
}

void MaskMapProcessor::ensureUniquePersistentId()
{
    if (slot == nullptr)
        return;
    juce::String pid;
    {
        const juce::SpinLock::ScopedLockType sl (nameLock);
        pid = persistentId;
    }
    if (pid.isEmpty() || registry->isPersistentIdInUse (pid, slot->id))
    {
        const juce::SpinLock::ScopedLockType sl (nameLock);
        persistentId = juce::Uuid().toString();
    }
}

EqSettings MaskMapProcessor::getEqSettings() const
{
    EqSettings s;
    raw.read (s);
    const juce::SpinLock::ScopedLockType sl (const_cast<juce::SpinLock&> (metaLock));
    for (int i = 0; i < kNumEqBands; ++i)
    {
        auto& b = s.bands[(size_t) i];
        b.recommended = meta[(size_t) i].recommended && b.approxEquals (lastRecommended.bands[(size_t) i]);
        b.triggerId = meta[(size_t) i].triggerId;
        b.triggerName = meta[(size_t) i].triggerName;
    }
    return s;
}

void MaskMapProcessor::applyEqSettings (const EqSettings& s, bool fromRecommended)
{
    {
        const juce::SpinLock::ScopedLockType sl (metaLock);
        for (int i = 0; i < kNumEqBands; ++i)
        {
            const auto& b = s.bands[(size_t) i];
            meta[(size_t) i].recommended = fromRecommended ? b.isActive() : b.recommended;
            meta[(size_t) i].triggerId = b.triggerId;
            meta[(size_t) i].triggerName = b.triggerName;
        }
    }
    params::writeToParameters (apvts, s);
    registry->wakeWorker();
}

void MaskMapProcessor::setBandFromUser (int i, const EqBand& band)
{
    if (i < 0 || i >= kNumEqBands)
        return;
    {
        const juce::SpinLock::ScopedLockType sl (metaLock);
        meta[(size_t) i].recommended = false;
        meta[(size_t) i].triggerId = band.triggerId;
        meta[(size_t) i].triggerName = band.triggerName;
    }
    params::writeBandToParameters (apvts, i, band);
    registry->wakeWorker();
    publishSendState();
}

void MaskMapProcessor::setPassthrough (bool on)
{
    params::setPassthroughParameter (apvts, on);
    publishSendState();
}

bool MaskMapProcessor::getPassthrough() const { return raw.readPassthrough(); }

void MaskMapProcessor::resetEq()
{
    EqSettings flat;
    for (int i = 0; i < kNumEqBands; ++i)
    {
        auto& b = flat.bands[(size_t) i];
        b.on = false;
        b.type = BandType::Bell;
        b.gain = 0.0f;
        b.q = 0.9f;
        b.threshold = -30.0f;
        b.freq = 1000.0f;
    }
    applyEqSettings (flat, false);
    {
        const juce::SpinLock::ScopedLockType sl (metaLock);
        lastRecommended = EqSettings();
    }
    publishSendState();
}

void MaskMapProcessor::undoRecommended()
{
    if (! undoAvailable)
        return;
    applyEqSettings (undoSettings, false);
    {
        const juce::SpinLock::ScopedLockType sl (metaLock);
        lastRecommended = undoSettings;
        for (int i = 0; i < kNumEqBands; ++i)
            meta[(size_t) i].recommended = undoSettings.bands[(size_t) i].recommended;
    }
    undoAvailable = false;
    publishSendState();
}

bool MaskMapProcessor::hasUndo() const { return undoAvailable; }

bool MaskMapProcessor::isHandEdited() const
{
    const auto s = getEqSettings();
    EqSettings rec;
    {
        const juce::SpinLock::ScopedLockType sl (const_cast<juce::SpinLock&> (metaLock));
        rec = lastRecommended;
    }
    return ! s.isFlat() && ! s.approxEquals (rec);
}

std::vector<std::pair<juce::String, juce::String>> MaskMapProcessor::getOtherSends() const
{
    std::vector<std::pair<juce::String, juce::String>> out;
    for (auto& s : registry->getSends())
    {
        if (slot != nullptr && s->id == slot->id)
            continue;
        const auto id = s->getIdentity();
        out.push_back ({ id.persistentId, id.name });
    }
    return out;
}

void MaskMapProcessor::publishSendState()
{
    if (slot == nullptr)
        return;
    SendIdentity id;
    id.persistentId = getPersistentId();
    id.name = getTrackName();
    id.colour = getTrackColour();
    id.hasHostColour = hasHostColour();
    slot->setIdentity (id);

    SendPublishedState p;
    p.eq = getEqSettings();
    p.passthrough = getPassthrough();
    p.handEdited = isHandEdited();
    p.hasUndo = undoAvailable;
    p.lastBatchId = lastBatchApplied;
    slot->setPublished (p);
}

// ============================================================================ timer
void MaskMapProcessor::pump()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    const bool manual = Registry::isManualMode();

    if (getMode() == Mode::Main)
    {
        if (registry->consumeDemoteRequest (this))
        {
            requestMode (Mode::Send);
            notice = "Another MaskMap took over as the Main, so this one is now a Send.";
            return;
        }
        if (! manual && now - lastHeartbeatMs > 1000.0)
        {
            lastHeartbeatMs = now;
            ipc::writeMainHeartbeat();
        }
    }
    else if (slot != nullptr)
    {
        EqCommand cmd;
        while (slot->popCommand (cmd))
        {
            switch (cmd.type)
            {
                case EqCommand::Type::ApplyRecommended:
                    undoSettings = getEqSettings();
                    undoAvailable = true;
                    applyEqSettings (cmd.settings, true);
                    {
                        const juce::SpinLock::ScopedLockType sl (metaLock);
                        lastRecommended = cmd.settings;
                    }
                    lastBatchApplied = cmd.batchId;
                    break;
                case EqCommand::Type::Undo: undoRecommended(); break;
                case EqCommand::Type::SetPassthrough: setPassthrough (cmd.flag); break;
                case EqCommand::Type::Reset: resetEq(); break;
            }
        }
        publishSendState();

        if (registry->hasMain())
            foreignMain = false;
        else if (! manual && now - lastForeignCheckMs > 2000.0)
        {
            lastForeignCheckMs = now;
            foreignMain = ipc::foreignMainAlive();
        }
        remoteMode = foreignMain && ! registry->hasMain();
        if (remoteMode.load())
        {
            if (! remoteWriter.isOpen())
                remoteWriter.open (getPersistentId());
            const auto f = slot->getLatestFrame();
            if (f.time != lastRemoteFrameTime)
            {
                lastRemoteFrameTime = f.time;
                remoteWriter.write (slot->getIdentity(), f);
            }
        }
        else if (remoteWriter.isOpen())
            remoteWriter.close();
    }

    ReferenceLoader::Result r;
    if (loader.takeResult (r))
    {
        if (r.ok)
            addReference (r.name, r.curve);
        else if (r.error != "Cancelled")
            loaderError = r.error;
    }
}

// ============================================================================ Main side
std::vector<MaskMapProcessor::Reference> MaskMapProcessor::getReferences() const
{
    const juce::ScopedLock sl (mainStateLock);
    return references;
}

void MaskMapProcessor::addReference (const juce::String& name, const Curve& c)
{
    std::vector<Curve> curves;
    {
        const juce::ScopedLock sl (mainStateLock);
        if (references.size() >= 3)
            references.erase (references.begin());
        references.push_back ({ name, c });
        for (auto& r : references)
            curves.push_back (r.curve);
    }
    if (mainEngine)
        mainEngine->setReferences (curves);
}

void MaskMapProcessor::removeReference (int index)
{
    std::vector<Curve> curves;
    {
        const juce::ScopedLock sl (mainStateLock);
        if (index >= 0 && index < (int) references.size())
            references.erase (references.begin() + index);
        for (auto& r : references)
            curves.push_back (r.curve);
    }
    if (mainEngine)
        mainEngine->setReferences (curves);
}

juce::String MaskMapProcessor::takeLoaderError()
{
    auto e = loaderError;
    loaderError.clear();
    return e;
}

std::vector<Marker> MaskMapProcessor::getMarkers() const
{
    const juce::ScopedLock sl (mainStateLock);
    return markers;
}

void MaskMapProcessor::addMarker (const juce::String& name, double time)
{
    std::vector<Marker> copy;
    {
        const juce::ScopedLock sl (mainStateLock);
        markers.push_back ({ time, name.isNotEmpty() ? name : juce::String ("Marker") });
        std::sort (markers.begin(), markers.end(), [] (auto& a, auto& b) { return a.time < b.time; });
        copy = markers;
    }
    if (mainEngine)
        mainEngine->setMarkers (copy);
}

void MaskMapProcessor::removeMarker (int index)
{
    std::vector<Marker> copy;
    {
        const juce::ScopedLock sl (mainStateLock);
        if (index >= 0 && index < (int) markers.size())
            markers.erase (markers.begin() + index);
        copy = markers;
    }
    if (mainEngine)
        mainEngine->setMarkers (copy);
}

void MaskMapProcessor::setLiveMode (bool live)
{
    liveMode = live;
    if (mainEngine)
    {
        mainEngine->setLiveMode (live);
        if (live)
            mainEngine->stopCapture();
    }
}

MainEngine::RecommendPlan MaskMapProcessor::getPlan (const juce::String& key, bool discard) const
{
    if (mainEngine == nullptr)
    {
        MainEngine::RecommendPlan p;
        p.reason = "Only the Main instance can work out fixes.";
        return p;
    }
    return mainEngine->planFor (key, discard);
}

bool MaskMapProcessor::applyRecommended (const juce::String& key, bool discardHandEdits, int batchId)
{
    auto plan = getPlan (key, discardHandEdits);
    if (! plan.possible)
        return false;
    auto target = registry->findSend (key);
    if (target == nullptr)
        return false;
    EqCommand cmd;
    cmd.type = EqCommand::Type::ApplyRecommended;
    cmd.settings = plan.plan;
    cmd.batchId = batchId;
    if (! target->postCommand (cmd))
        return false;
    mainEngine->markApplied (key);
    return true;
}

int MaskMapProcessor::applyAll (bool overwriteHandEdited)
{
    if (mainEngine == nullptr)
        return 0;
    auto snap = mainEngine->getSnapshot();
    const int batch = ++batchCounter;
    juce::StringArray applied;
    for (size_t i = 0; i < snap->tracks.size(); ++i)
    {
        const auto& key = snap->tracks[i].key;
        auto plan = getPlan (key, false);
        if (! plan.possible && ! overwriteHandEdited)
            continue;
        if (plan.handEdited && ! overwriteHandEdited)
            continue;
        if (applyRecommended (key, plan.handEdited && overwriteHandEdited, batch))
            applied.add (key);
    }
    if (! applied.isEmpty())
        lastBatch = applied;
    return applied.size();
}

void MaskMapProcessor::undoTrack (const juce::String& key)
{
    if (auto target = registry->findSend (key))
    {
        EqCommand cmd;
        cmd.type = EqCommand::Type::Undo;
        target->postCommand (cmd);
    }
}

void MaskMapProcessor::undoAll()
{
    for (auto& key : lastBatch)
        undoTrack (key);
    lastBatch.clear();
}

void MaskMapProcessor::setTrackPassthrough (const juce::String& key, bool on)
{
    if (auto target = registry->findSend (key))
    {
        EqCommand cmd;
        cmd.type = EqCommand::Type::SetPassthrough;
        cmd.flag = on;
        target->postCommand (cmd);
    }
}

void MaskMapProcessor::setBypassAll (bool on)
{
    bypassAll = on;
    for (auto& s : registry->getSends())
    {
        EqCommand cmd;
        cmd.type = EqCommand::Type::SetPassthrough;
        cmd.flag = on;
        s->postCommand (cmd);
    }
}

// ============================================================================ state
juce::ValueTree MaskMapProcessor::saveState() const
{
    juce::ValueTree root ("MaskMapState");
    root.setProperty ("version", 1, nullptr);
    root.setProperty ("mode", getMode() == Mode::Main ? "main" : "send", nullptr);
    {
        const juce::SpinLock::ScopedLockType sl (nameLock);
        root.setProperty ("persistentId", persistentId, nullptr);
        root.setProperty ("userName", userName, nullptr);
    }
    root.setProperty ("liveMode", liveMode.load(), nullptr);
    root.setProperty ("bypassAll", bypassAll.load(), nullptr);
    root.setProperty ("undoAvailable", undoAvailable, nullptr);

    root.appendChild (const_cast<juce::AudioProcessorValueTreeState&> (apvts).copyState(), nullptr);
    {
        const juce::SpinLock::ScopedLockType sl (const_cast<juce::SpinLock&> (metaLock));
        juce::ValueTree m ("BandMeta");
        for (int i = 0; i < kNumEqBands; ++i)
        {
            juce::ValueTree b ("Band");
            b.setProperty ("index", i, nullptr);
            b.setProperty ("recommended", meta[(size_t) i].recommended, nullptr);
            b.setProperty ("triggerId", meta[(size_t) i].triggerId, nullptr);
            b.setProperty ("triggerName", meta[(size_t) i].triggerName, nullptr);
            m.appendChild (b, nullptr);
        }
        root.appendChild (m, nullptr);
        root.appendChild (lastRecommended.toValueTree ("LastRecommended"), nullptr);
    }
    root.appendChild (undoSettings.toValueTree ("UndoSettings"), nullptr);

    const juce::ScopedLock sl (mainStateLock);
    juce::ValueTree refs ("References");
    for (auto& r : references)
    {
        juce::ValueTree t ("Reference");
        t.setProperty ("name", r.name, nullptr);
        t.setProperty ("curve", r.curve.toString(), nullptr);
        refs.appendChild (t, nullptr);
    }
    root.appendChild (refs, nullptr);
    juce::ValueTree ms ("Markers");
    for (auto& m : markers)
    {
        juce::ValueTree t ("Marker");
        t.setProperty ("time", m.time, nullptr);
        t.setProperty ("name", m.name, nullptr);
        ms.appendChild (t, nullptr);
    }
    root.appendChild (ms, nullptr);
    return root;
}

void MaskMapProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = saveState().createXml())
        copyXmlToBinary (*xml, destData);
}

void MaskMapProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr)
        return;
    auto root = juce::ValueTree::fromXml (*xml);
    if (! root.hasType ("MaskMapState"))
        return;

    auto p = root.getChildWithName (apvts.state.getType());
    if (p.isValid())
        apvts.replaceState (p.createCopy());

    {
        const juce::SpinLock::ScopedLockType sl (nameLock);
        const auto pid = root.getProperty ("persistentId").toString();
        if (pid.isNotEmpty())
            persistentId = pid;
        userName = root.getProperty ("userName").toString();
    }
    liveMode = (bool) root.getProperty ("liveMode", true);
    bypassAll = (bool) root.getProperty ("bypassAll", false);
    undoAvailable = (bool) root.getProperty ("undoAvailable", false);
    {
        const juce::SpinLock::ScopedLockType sl (metaLock);
        auto m = root.getChildWithName ("BandMeta");
        for (auto b : m)
        {
            const int i = b.getProperty ("index", -1);
            if (i < 0 || i >= kNumEqBands)
                continue;
            meta[(size_t) i].recommended = b.getProperty ("recommended", false);
            meta[(size_t) i].triggerId = b.getProperty ("triggerId").toString();
            meta[(size_t) i].triggerName = b.getProperty ("triggerName").toString();
        }
        lastRecommended = EqSettings::fromValueTree (root.getChildWithName ("LastRecommended"));
    }
    undoSettings = EqSettings::fromValueTree (root.getChildWithName ("UndoSettings"));

    std::vector<Curve> curves;
    std::vector<Marker> ms;
    {
        const juce::ScopedLock sl (mainStateLock);
        references.clear();
        for (auto t : root.getChildWithName ("References"))
        {
            auto c = Curve::fromString (t.getProperty ("curve").toString());
            if (c.valid)
                references.push_back ({ t.getProperty ("name").toString(), c });
        }
        markers.clear();
        for (auto t : root.getChildWithName ("Markers"))
            markers.push_back ({ (double) t.getProperty ("time"), t.getProperty ("name").toString() });
        for (auto& r : references)
            curves.push_back (r.curve);
        ms = markers;
    }

    const auto requested = root.getProperty ("mode").toString() == "main" ? Mode::Main : Mode::Send;
    auto apply = [this, requested, curves, ms]
    {
        applyModeFromState (requested);
        if (mainEngine)
        {
            mainEngine->setReferences (curves);
            mainEngine->setMarkers (ms);
            mainEngine->setLiveMode (liveMode.load());
        }
        ensureUniquePersistentId();
        publishSendState();
        ++modeChangeCounter;
    };
    if (juce::MessageManager::existsAndIsCurrentThread())
        apply();
    else
        juce::MessageManager::callAsync ([safe = juce::WeakReference<MaskMapProcessor> (this), apply]
        {
            if (safe != nullptr)
                apply();
        });
}

juce::AudioProcessorEditor* MaskMapProcessor::createEditor()
{
    return new MaskMapEditor (*this);
}
} // namespace mm

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new mm::MaskMapProcessor();
}
