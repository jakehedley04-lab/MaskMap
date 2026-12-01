#pragma once

#include <atomic>
#include <cstdint>
#include <optional>
#include <array>
#include <juce_core/juce_core.h>
#include <juce_graphics/juce_graphics.h>
#include "../Core/FixTypes.h"

// The "switchboard" that lets every MaskMap instance find the others.
//
// All data lives in one fixed block of plain memory. On Windows that block is
// named shared memory, so instances in DIFFERENT processes (DAWs that sandbox
// plugins) still see each other. If that fails, it falls back to ordinary
// memory inside this process. Nothing here ever locks or allocates, so the
// audio thread may read it.
namespace maskmap
{
    constexpr int kMaxSlots = 128;
    constexpr int kFrameRing = 16;
    constexpr int kMaxTriggers = 4;
    constexpr int64_t kAliveTimeoutMs = 3000;

    namespace frameflags { enum : int32_t { silent = 1, playing = 2 }; }

    struct BridgeFrame
    {
        std::atomic<uint32_t> seq;
        uint32_t counter;
        float timeSec;
        int32_t flags;
        float bandsDb[kNumBands];
    };

    struct BridgeSlot
    {
        std::atomic<int32_t>  state;        // 0 free, 1 in use
        std::atomic<uint64_t> owner;        // random token of the owning instance
        std::atomic<int64_t>  heartbeatMs;
        std::atomic<int64_t>  bypassedMs;   // last time the host bypassed this Send

        std::atomic<uint32_t> idSeq;
        char uuid[40];
        char name[64];
        uint32_t colour;
        int32_t hasColour;

        std::atomic<uint32_t> frameCount;
        BridgeFrame frames[kFrameRing];

        std::atomic<uint32_t> fixSeq;        // written by the Main
        std::atomic<uint32_t> fixVersion;
        FixSettings fixes;

        std::atomic<uint32_t> appliedSeq;    // written by the Send: what it's actually using
        FixSettings applied;

        std::atomic<float> triggerFreq[kMaxTriggers];   // Main asks this Send to publish band envelopes
        std::atomic<float> triggerEnvDb[kMaxTriggers];  // written by this Send's audio thread
    };

    struct BridgeMemory
    {
        std::atomic<uint32_t> magic;
        std::atomic<uint64_t> mainOwner;
        std::atomic<int64_t>  mainHeartbeatMs;
        std::atomic<int32_t>  ecoOff;          // 0 = Eco mode on (the default)
        std::atomic<int32_t>  compareBefore;   // Before/After: 1 = "Before" (fixes bypassed)
        std::atomic<float>    compareGainDb;   // loudness match for "Before"
        std::atomic<int32_t>  fixesDisabled;   // the Main's "Fixes on/off" parameter
        BridgeSlot slots[kMaxSlots];
    };

    class Registry
    {
    public:
        static Registry& get();

        bool isCrossProcess() const noexcept { return crossProcess; }
        BridgeMemory& mem() noexcept { return *memory; }
        static int64_t nowMs() noexcept;
        static uint64_t makeToken();

        //== Slots (one per Send instance) =====================================
        int  claimSlot (uint64_t token);
        void releaseSlot (int index, uint64_t token);
        bool ownsSlot (int index, uint64_t token) const noexcept;
        void heartbeat (int index) noexcept;
        bool isSlotAlive (int index) const noexcept;
        uint64_t slotOwner (int index) const noexcept;

        struct Identity { juce::String uuid, name; std::optional<juce::Colour> colour; };
        void writeIdentity (int index, const juce::String& uuid, const juce::String& name, std::optional<juce::Colour>);
        bool readIdentity (int index, Identity&) const;
        int  findSlotByUuid (const juce::String& uuid) const;

        struct Frame { uint32_t counter = 0; float timeSec = 0; int32_t flags = 0; BandArray bandsDb {}; };
        void pushFrame (int index, float timeSec, int32_t flags, const float* bandsDb) noexcept;
        /** Copies frames newer than 'lastCounter' (oldest first) and updates it. */
        int  readNewFrames (int index, uint32_t& lastCounter, Frame* out, int maxFrames) const noexcept;

        void writeFixes (int index, const FixSettings&) noexcept;               // Main -> Send
        bool readFixes (int index, FixSettings&, uint32_t& version) const noexcept;
        void writeApplied (int index, const FixSettings&) noexcept;             // Send -> Main
        bool readApplied (int index, FixSettings&) const noexcept;

        //== The Main role ======================================================
        bool tryClaimMain (uint64_t token) noexcept;   // false if another live Main exists
        void forceMain (uint64_t token) noexcept;      // hand the role over
        void releaseMain (uint64_t token) noexcept;
        bool isMain (uint64_t token) const noexcept;
        bool isMainAlive() const noexcept;
        bool anotherMainAlive (uint64_t myToken) const noexcept;
        void mainHeartbeat (uint64_t token) noexcept;

        //== Session-wide settings =============================================
        bool ecoMode() const noexcept            { return memory->ecoOff.load (std::memory_order_relaxed) == 0; }
        void setEcoMode (bool on) noexcept       { memory->ecoOff.store (on ? 0 : 1); }
        bool compareBefore() const noexcept      { return memory->compareBefore.load (std::memory_order_relaxed) != 0; }
        float compareGainDb() const noexcept     { return memory->compareGainDb.load (std::memory_order_relaxed); }
        void setCompare (bool before, float gainDb) noexcept { memory->compareGainDb.store (gainDb); memory->compareBefore.store (before ? 1 : 0); }
        bool fixesEnabled() const noexcept       { return memory->fixesDisabled.load (std::memory_order_relaxed) == 0; }
        void setFixesEnabled (bool on) noexcept  { memory->fixesDisabled.store (on ? 0 : 1); }

        /** Tests only: wipe everything. */
        void resetForTests();

    private:
        Registry();
        BridgeMemory* memory = nullptr;
        bool crossProcess = false;
        std::unique_ptr<char[]> localBlock;
    };

    // Platform part (Windows named shared memory). Returns nullptr on failure.
    void* openSharedBridgeMemory (size_t bytes);
}
