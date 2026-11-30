#include "Registry.h"
#include <mutex>

namespace mm
{
// ============================================================================ SendSlot
SendSlot::SendSlot (juce::uint32 runtimeId) : id (runtimeId)
{
    audioBuf.resize ((size_t) kAudioFifoSize);
    markerBuf.resize (512);
    frameBuf.resize ((size_t) kFrameFifoSize);
    cmdBuf.resize (32);
    readScratch.resize (4096);
    pendingMarkers.reserve (512);
}

void SendSlot::setIdentity (const SendIdentity& i)
{
    const juce::SpinLock::ScopedLockType sl (infoLock);
    identity = i;
}

SendIdentity SendSlot::getIdentity() const
{
    const juce::SpinLock::ScopedLockType sl (infoLock);
    return identity;
}

void SendSlot::setPublished (const SendPublishedState& p)
{
    const juce::SpinLock::ScopedLockType sl (infoLock);
    published = p;
}

SendPublishedState SendSlot::getPublished() const
{
    const juce::SpinLock::ScopedLockType sl (infoLock);
    return published;
}

void SendSlot::pushAudio (const float* const* ch, int numCh, int n, double hostTime, bool fromHost, double sr) noexcept
{
    if (numCh <= 0 || n <= 0)
        return;
    if (audioFifo.getFreeSpace() < n || markerFifo.getFreeSpace() < 1)
        return; // consumer is behind: drop this block rather than block the audio thread

    {
        const auto scope = markerFifo.write (1);
        Marker m { samplesWritten, hostTime, sr, fromHost };
        if (scope.blockSize1 > 0) markerBuf[(size_t) scope.startIndex1] = m;
        else if (scope.blockSize2 > 0) markerBuf[(size_t) scope.startIndex2] = m;
    }

    const auto scope = audioFifo.write (n);
    const float gain = 1.0f / (float) numCh;
    auto writeRange = [&] (int dstStart, int count, int srcOffset)
    {
        for (int i = 0; i < count; ++i)
        {
            float s = 0;
            for (int c = 0; c < numCh; ++c)
                s += ch[c][srcOffset + i];
            audioBuf[(size_t) (dstStart + i)] = s * gain;
        }
    };
    writeRange (scope.startIndex1, scope.blockSize1, 0);
    writeRange (scope.startIndex2, scope.blockSize2, scope.blockSize1);
    samplesWritten += n;
}

void SendSlot::updateTriggerLevels (const float* const* ch, int numCh, int n, double sr) noexcept
{
    // two cascaded one-poles at ~150 Hz for the "low" detector, plus a full-band peak follower
    const double a = 1.0 - std::exp (-2.0 * juce::MathConstants<double>::pi * 150.0 / sr);
    const double rel = std::exp (-1.0 / (0.08 * sr));
    double lp1 = lpState1, lp2 = lpState2, le = lowEnv, fe = fullEnv;
    for (int i = 0; i < n; ++i)
    {
        double x = 0;
        for (int c = 0; c < numCh; ++c)
            x += ch[c][i];
        x /= juce::jmax (1, numCh);
        lp1 += a * (x - lp1);
        lp2 += a * (lp1 - lp2);
        const double al = std::abs (lp2), af = std::abs (x);
        le = al > le ? al : le * rel;
        fe = af > fe ? af : fe * rel;
    }
    lpState1 = lp1; lpState2 = lp2; lowEnv = le; fullEnv = fe;
    trigger->lowDb.store ((float) (20.0 * std::log10 (juce::jmax (1.0e-6, le))), std::memory_order_relaxed);
    trigger->fullDb.store ((float) (20.0 * std::log10 (juce::jmax (1.0e-6, fe))), std::memory_order_relaxed);
}

bool SendSlot::postCommand (const EqCommand& c)
{
    if (cmdFifo.getFreeSpace() < 1)
        return false;
    const auto scope = cmdFifo.write (1);
    cmdBuf[(size_t) (scope.blockSize1 > 0 ? scope.startIndex1 : scope.startIndex2)] = c;
    return true;
}

bool SendSlot::popCommand (EqCommand& c)
{
    if (cmdFifo.getNumReady() < 1)
        return false;
    const auto scope = cmdFifo.read (1);
    c = cmdBuf[(size_t) (scope.blockSize1 > 0 ? scope.startIndex1 : scope.startIndex2)];
    return true;
}

int SendSlot::popFrames (TrackFrame* dest, int max)
{
    const int n = juce::jmin (max, frameFifo.getNumReady());
    if (n <= 0)
        return 0;
    const auto scope = frameFifo.read (n);
    int k = 0;
    for (int i = 0; i < scope.blockSize1; ++i) dest[k++] = frameBuf[(size_t) (scope.startIndex1 + i)];
    for (int i = 0; i < scope.blockSize2; ++i) dest[k++] = frameBuf[(size_t) (scope.startIndex2 + i)];
    return n;
}

TrackFrame SendSlot::getLatestFrame() const
{
    const juce::SpinLock::ScopedLockType sl (latestLock);
    return latest;
}

void SendSlot::runAnalysis()
{
    // collect timing markers
    {
        const int n = markerFifo.getNumReady();
        if (n > 0)
        {
            const auto scope = markerFifo.read (n);
            for (int i = 0; i < scope.blockSize1; ++i) pendingMarkers.push_back (markerBuf[(size_t) (scope.startIndex1 + i)]);
            for (int i = 0; i < scope.blockSize2; ++i) pendingMarkers.push_back (markerBuf[(size_t) (scope.startIndex2 + i)]);
        }
    }

    for (;;)
    {
        const int ready = audioFifo.getNumReady();
        if (ready <= 0)
            break;

        // apply markers that start at or before the next sample
        while (pendingHead < pendingMarkers.size() && pendingMarkers[pendingHead].sampleIndex <= samplesRead)
            current = pendingMarkers[pendingHead++];
        if (! analyser.isPrepared() || std::abs (analyser.getSampleRate() - current.sampleRate) > 1.0)
        {
            const int order = BandAnalyser::fftOrderFor (current.sampleRate);
            analyser.prepare (current.sampleRate, order, (int) std::lround (current.sampleRate / 20.0), 1);
            analyserOffset = samplesRead;
        }

        // read up to the next marker so each chunk has one time reference
        int todo = juce::jmin (ready, (int) readScratch.size());
        if (pendingHead < pendingMarkers.size())
            todo = (int) juce::jmin ((juce::int64) todo, juce::jmax ((juce::int64) 1, pendingMarkers[pendingHead].sampleIndex - samplesRead));

        const auto scope = audioFifo.read (todo);
        int k = 0;
        for (int i = 0; i < scope.blockSize1; ++i) readScratch[(size_t) k++] = audioBuf[(size_t) (scope.startIndex1 + i)];
        for (int i = 0; i < scope.blockSize2; ++i) readScratch[(size_t) k++] = audioBuf[(size_t) (scope.startIndex2 + i)];

        const float* chans[1] = { readScratch.data() };
        const double sr = current.sampleRate;
        const int halfWindow = analyser.getFftSize() / 2;
        analyser.push (chans, 1, todo, [&] (juce::int64 endSample, const BandArray& p)
        {
            TrackFrame f;
            const juce::int64 centre = analyserOffset + endSample - halfWindow;
            f.time = current.hostTime + (double) (centre - current.sampleIndex) / sr;
            f.timeFromHost = current.fromHost;
            double total = 0;
            for (int b = 0; b < kNumBands; ++b)
            {
                f.db[(size_t) b] = powerToDb (p[(size_t) b]);
                total += p[(size_t) b];
            }
            f.totalDb = powerToDb (total);
            if (frameFifo.getFreeSpace() > 0)
            {
                const auto ws = frameFifo.write (1);
                frameBuf[(size_t) (ws.blockSize1 > 0 ? ws.startIndex1 : ws.startIndex2)] = f;
            }
            {
                const juce::SpinLock::ScopedLockType sl (latestLock);
                latest = f;
            }
            lastFrameMs = juce::Time::getMillisecondCounterHiRes();
        });
        samplesRead += todo;
    }

    // compact the consumed markers
    if (pendingHead > 0)
    {
        pendingMarkers.erase (pendingMarkers.begin(), pendingMarkers.begin() + (std::ptrdiff_t) pendingHead);
        pendingHead = 0;
    }
}

// ============================================================================ Registry
static std::atomic<bool> gManualMode { false };

void Registry::setManualMode (bool m) { gManualMode = m; }
bool Registry::isManualMode() { return gManualMode.load(); }

std::shared_ptr<Registry> Registry::getInstance()
{
    static std::mutex m;
    static std::weak_ptr<Registry> weak;
    std::lock_guard<std::mutex> lock (m);
    if (auto existing = weak.lock())
        return existing;
    std::shared_ptr<Registry> r (new Registry());
    weak = r;
    return r;
}

Registry::Registry() : juce::Thread ("MaskMap registry")
{
    if (! gManualMode.load())
        startThread (juce::Thread::Priority::normal);
}

Registry::~Registry()
{
    stopThread (2000);
}

void Registry::run()
{
    while (! threadShouldExit())
    {
        runWorkerOnce();
        // 20 ms is plenty: FIFOs hold over a second of audio and EQ edits call wakeWorker().
        wait (20);
    }
}

std::shared_ptr<SendSlot> Registry::addSend()
{
    const juce::ScopedLock sl (sendsLock);
    auto s = std::make_shared<SendSlot> (nextId++);
    sends.push_back (s);
    ++sendListVersion;
    return s;
}

void Registry::removeSend (juce::uint32 id)
{
    const juce::ScopedLock sl (sendsLock);
    sends.erase (std::remove_if (sends.begin(), sends.end(), [id] (auto& s) { return s->id == id; }), sends.end());
    ++sendListVersion;
}

std::vector<std::shared_ptr<SendSlot>> Registry::getSends() const
{
    const juce::ScopedLock sl (sendsLock);
    return sends;
}

std::shared_ptr<SendSlot> Registry::findSend (const juce::String& pid) const
{
    if (pid.isEmpty())
        return {};
    const juce::ScopedLock sl (sendsLock);
    for (auto& s : sends)
        if (s->getIdentity().persistentId == pid)
            return s;
    return {};
}

bool Registry::isPersistentIdInUse (const juce::String& pid, juce::uint32 exceptId) const
{
    const juce::ScopedLock sl (sendsLock);
    for (auto& s : sends)
        if (s->id != exceptId && s->getIdentity().persistentId == pid)
            return true;
    return false;
}

bool Registry::tryClaimMain (Owner o)
{
    const juce::ScopedLock sl (mainLock);
    if (mainOwner != nullptr && mainOwner != o)
        return false;
    mainOwner = o;
    mainPresent = true;
    return true;
}

void Registry::forceClaimMain (Owner o)
{
    const juce::ScopedLock sl (mainLock);
    if (mainOwner != nullptr && mainOwner != o)
        demoteRequests.push_back (mainOwner);
    mainOwner = o;
    mainPresent = true;
}

void Registry::releaseMain (Owner o)
{
    const juce::ScopedLock sl (mainLock);
    if (mainOwner == o)
    {
        mainOwner = nullptr;
        mainPresent = false;
    }
    demoteRequests.erase (std::remove (demoteRequests.begin(), demoteRequests.end(), o), demoteRequests.end());
}

bool Registry::isMain (Owner o) const
{
    const juce::ScopedLock sl (mainLock);
    return mainOwner == o;
}

bool Registry::consumeDemoteRequest (Owner o)
{
    const juce::ScopedLock sl (mainLock);
    auto it = std::find (demoteRequests.begin(), demoteRequests.end(), o);
    if (it == demoteRequests.end())
        return false;
    demoteRequests.erase (it);
    return true;
}

void Registry::addEqClient (EqClient* c)
{
    const juce::ScopedLock sl (clientsLock);
    clients.push_back (c);
}

void Registry::removeEqClient (EqClient* c)
{
    const juce::ScopedLock sl (clientsLock); // waits for any in-flight update on the worker
    clients.erase (std::remove (clients.begin(), clients.end(), c), clients.end());
}

void Registry::runWorkerOnce()
{
    for (auto& s : getSends())
        s->runAnalysis();

    const juce::ScopedLock sl (clientsLock);
    for (auto* c : clients)
        c->updateEqCoefficients();
}
} // namespace mm
