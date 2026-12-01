#include "Registry.h"
#include <cstring>

namespace maskmap
{
    static_assert (std::atomic<float>::is_always_lock_free, "atomics must be lock-free for shared memory");
    static_assert (std::atomic<int64_t>::is_always_lock_free, "atomics must be lock-free for shared memory");
    static_assert (std::atomic<uint64_t>::is_always_lock_free, "atomics must be lock-free for shared memory");

    constexpr uint32_t kMagic = 0x4d4d4231; // "MMB1"

    namespace
    {
        // Single-writer sequence lock: readers retry if a write happened meanwhile.
        template <typename Fn>
        void seqWrite (std::atomic<uint32_t>& seq, Fn&& fn) noexcept
        {
            const auto s = seq.load (std::memory_order_relaxed);
            seq.store (s + 1, std::memory_order_relaxed);
            std::atomic_thread_fence (std::memory_order_release);
            fn();
            std::atomic_thread_fence (std::memory_order_release);
            seq.store (s + 2, std::memory_order_release);
        }

        template <typename Fn>
        bool seqRead (const std::atomic<uint32_t>& seq, Fn&& fn) noexcept
        {
            for (int tries = 0; tries < 16; ++tries)
            {
                const auto s1 = seq.load (std::memory_order_acquire);
                if (s1 & 1u) continue;
                fn();
                std::atomic_thread_fence (std::memory_order_acquire);
                if (seq.load (std::memory_order_relaxed) == s1)
                    return true;
            }
            return false;
        }
    }

    Registry& Registry::get()
    {
        static Registry r;
        return r;
    }

    Registry::Registry()
    {
        if (auto* p = openSharedBridgeMemory (sizeof (BridgeMemory)))
        {
            memory = static_cast<BridgeMemory*> (p);
            crossProcess = true;
        }
        else
        {
            localBlock.reset (new char[sizeof (BridgeMemory)]());
            memory = reinterpret_cast<BridgeMemory*> (localBlock.get());
        }

        uint32_t expected = 0;
        memory->magic.compare_exchange_strong (expected, kMagic);
    }

    void Registry::resetForTests()
    {
        std::memset ((void*) memory, 0, sizeof (BridgeMemory));
        memory->magic.store (kMagic);
    }

    int64_t Registry::nowMs() noexcept { return (int64_t) juce::Time::currentTimeMillis(); }

    uint64_t Registry::makeToken()
    {
        uint64_t t = 0;
        while (t == 0)
            t = (uint64_t) juce::Random::getSystemRandom().nextInt64() ^ (uint64_t) juce::Time::getHighResolutionTicks();
        return t;
    }

    //==========================================================================
    int Registry::claimSlot (uint64_t token)
    {
        const auto now = nowMs();
        for (int i = 0; i < kMaxSlots; ++i)
        {
            auto& s = memory->slots[i];
            int32_t freeState = 0;
            bool claimed = s.state.compare_exchange_strong (freeState, 1);

            if (! claimed && now - s.heartbeatMs.load() > kAliveTimeoutMs * 4)
            {
                // Left behind by a crashed process: take it over.
                auto oldOwner = s.owner.load();
                claimed = s.owner.compare_exchange_strong (oldOwner, token);
            }
            else if (claimed)
            {
                s.owner.store (token);
            }

            if (claimed)
            {
                s.heartbeatMs.store (now);
                s.bypassedMs.store (0);
                s.fixVersion.store (0);
                for (int k = 0; k < kMaxTriggers; ++k) { s.triggerFreq[k].store (0.0f); s.triggerEnvDb[k].store (-120.0f); }
                seqWrite (s.fixSeq, [&] { s.fixes = FixSettings(); });
                seqWrite (s.appliedSeq, [&] { s.applied = FixSettings(); });
                return i;
            }
        }
        return -1;
    }

    void Registry::releaseSlot (int index, uint64_t token)
    {
        if (index < 0 || index >= kMaxSlots) return;
        auto& s = memory->slots[index];
        auto expected = token;
        if (s.owner.compare_exchange_strong (expected, 0))
        {
            s.heartbeatMs.store (0);
            for (int k = 0; k < kMaxTriggers; ++k) s.triggerFreq[k].store (0.0f);
            s.state.store (0);
        }
    }

    bool Registry::ownsSlot (int index, uint64_t token) const noexcept
    {
        return index >= 0 && index < kMaxSlots && memory->slots[index].owner.load() == token;
    }

    uint64_t Registry::slotOwner (int index) const noexcept
    {
        return index >= 0 && index < kMaxSlots ? memory->slots[index].owner.load() : 0;
    }

    void Registry::heartbeat (int index) noexcept
    {
        if (index >= 0 && index < kMaxSlots) memory->slots[index].heartbeatMs.store (nowMs());
    }

    bool Registry::isSlotAlive (int index) const noexcept
    {
        if (index < 0 || index >= kMaxSlots) return false;
        const auto& s = memory->slots[index];
        return s.state.load() == 1 && s.owner.load() != 0 && nowMs() - s.heartbeatMs.load() < kAliveTimeoutMs;
    }

    void Registry::writeIdentity (int index, const juce::String& uuid, const juce::String& name, std::optional<juce::Colour> colour)
    {
        if (index < 0 || index >= kMaxSlots) return;
        auto& s = memory->slots[index];
        seqWrite (s.idSeq, [&]
        {
            std::memset (s.uuid, 0, sizeof (s.uuid));
            std::memset (s.name, 0, sizeof (s.name));
            uuid.copyToUTF8 (s.uuid, sizeof (s.uuid));
            name.copyToUTF8 (s.name, sizeof (s.name));
            s.colour = colour.has_value() ? colour->getARGB() : 0;
            s.hasColour = colour.has_value() ? 1 : 0;
        });
    }

    bool Registry::readIdentity (int index, Identity& out) const
    {
        if (index < 0 || index >= kMaxSlots) return false;
        const auto& s = memory->slots[index];
        char uuid[40], name[64]; uint32_t col = 0; int32_t has = 0;
        if (! seqRead (s.idSeq, [&] { std::memcpy (uuid, s.uuid, sizeof (uuid)); std::memcpy (name, s.name, sizeof (name)); col = s.colour; has = s.hasColour; }))
            return false;
        uuid[39] = 0; name[63] = 0;
        out.uuid = juce::String::fromUTF8 (uuid);
        out.name = juce::String::fromUTF8 (name);
        out.colour = has ? std::optional<juce::Colour> (juce::Colour (col)) : std::nullopt;
        return true;
    }

    int Registry::findSlotByUuid (const juce::String& uuid) const
    {
        if (uuid.isEmpty()) return -1;
        Identity id;
        for (int i = 0; i < kMaxSlots; ++i)
            if (isSlotAlive (i) && readIdentity (i, id) && id.uuid == uuid)
                return i;
        return -1;
    }

    //==========================================================================
    void Registry::pushFrame (int index, float timeSec, int32_t flags, const float* bands) noexcept
    {
        if (index < 0 || index >= kMaxSlots) return;
        auto& s = memory->slots[index];
        const auto counter = s.frameCount.load() + 1;
        auto& f = s.frames[counter % kFrameRing];
        seqWrite (f.seq, [&]
        {
            f.counter = counter;
            f.timeSec = timeSec;
            f.flags = flags;
            std::memcpy (f.bandsDb, bands, sizeof (f.bandsDb));
        });
        s.frameCount.store (counter, std::memory_order_release);
    }

    int Registry::readNewFrames (int index, uint32_t& last, Frame* out, int maxFrames) const noexcept
    {
        if (index < 0 || index >= kMaxSlots) return 0;
        const auto& s = memory->slots[index];
        const auto newest = s.frameCount.load (std::memory_order_acquire);
        if (newest == last) return 0;
        if (newest < last || newest - last > (uint32_t) kFrameRing) last = newest > (uint32_t) kFrameRing ? newest - kFrameRing : 0;

        int n = 0;
        for (auto c = last + 1; c <= newest && n < maxFrames; ++c)
        {
            const auto& f = s.frames[c % kFrameRing];
            Frame tmp;
            if (seqRead (f.seq, [&] { tmp.counter = f.counter; tmp.timeSec = f.timeSec; tmp.flags = f.flags; std::memcpy (tmp.bandsDb.data(), f.bandsDb, sizeof (f.bandsDb)); })
                && tmp.counter == c)
                out[n++] = tmp;
        }
        last = newest;
        return n;
    }

    void Registry::writeFixes (int index, const FixSettings& fx) noexcept
    {
        if (index < 0 || index >= kMaxSlots) return;
        auto& s = memory->slots[index];
        seqWrite (s.fixSeq, [&] { s.fixes = fx; });
        s.fixVersion.fetch_add (1, std::memory_order_release);
    }

    bool Registry::readFixes (int index, FixSettings& out, uint32_t& version) const noexcept
    {
        if (index < 0 || index >= kMaxSlots) return false;
        const auto& s = memory->slots[index];
        version = s.fixVersion.load (std::memory_order_acquire);
        return seqRead (s.fixSeq, [&] { std::memcpy ((void*) &out, (const void*) &s.fixes, sizeof (FixSettings)); });
    }

    void Registry::writeApplied (int index, const FixSettings& fx) noexcept
    {
        if (index < 0 || index >= kMaxSlots) return;
        auto& s = memory->slots[index];
        seqWrite (s.appliedSeq, [&] { s.applied = fx; });
    }

    bool Registry::readApplied (int index, FixSettings& out) const noexcept
    {
        if (index < 0 || index >= kMaxSlots) return false;
        const auto& s = memory->slots[index];
        return seqRead (s.appliedSeq, [&] { std::memcpy ((void*) &out, (const void*) &s.applied, sizeof (FixSettings)); });
    }

    //==========================================================================
    bool Registry::tryClaimMain (uint64_t token) noexcept
    {
        auto current = memory->mainOwner.load();
        if (current == token) return true;
        if (current != 0 && isMainAlive()) return false;
        if (memory->mainOwner.compare_exchange_strong (current, token))
        {
            memory->mainHeartbeatMs.store (nowMs());
            return true;
        }
        return false;
    }

    void Registry::forceMain (uint64_t token) noexcept
    {
        memory->mainOwner.store (token);
        memory->mainHeartbeatMs.store (nowMs());
    }

    void Registry::releaseMain (uint64_t token) noexcept
    {
        auto expected = token;
        if (memory->mainOwner.compare_exchange_strong (expected, 0))
        {
            memory->mainHeartbeatMs.store (0);
            memory->compareBefore.store (0);
        }
    }

    bool Registry::isMain (uint64_t token) const noexcept { return token != 0 && memory->mainOwner.load() == token; }

    bool Registry::isMainAlive() const noexcept
    {
        return memory->mainOwner.load() != 0 && nowMs() - memory->mainHeartbeatMs.load() < kAliveTimeoutMs;
    }

    bool Registry::anotherMainAlive (uint64_t myToken) const noexcept
    {
        const auto o = memory->mainOwner.load();
        return o != 0 && o != myToken && isMainAlive();
    }

    void Registry::mainHeartbeat (uint64_t token) noexcept
    {
        if (isMain (token)) memory->mainHeartbeatMs.store (nowMs());
    }
}
