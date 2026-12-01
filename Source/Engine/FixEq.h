#pragma once

#include <atomic>
#include <array>
#include <juce_audio_basics/juce_audio_basics.h>
#include "../Core/Dsp.h"
#include "../Core/FixTypes.h"
#include "../Comms/Registry.h"

namespace maskmap
{
    /** The built-in fix EQ of a Send (B4/B5). Up to 8 biquad bands plus a
        volume trim. Zero latency. Nothing is allocated or locked here.

        - New settings arrive from the background thread through a sequence
          lock and are picked up at the start of the next audio block.
        - Every change glides (about 1 s), coefficients are recalculated every
          32 samples only while something is moving.
        - With no active bands and 0 dB level, the buffer isn't touched at all,
          so the output is bit-identical to the input. */
    class FixEq
    {
    public:
        static constexpr int chunk = 32;

        void prepare (double sampleRate);

        /** Background/message thread. glideSeconds = 0 -> jump (session load). */
        void setTargets (const FixSettings& settings, float glideSeconds);

        /** Background thread: which registry slot triggers each dynamic band
            (index = band index in the settings), or -1. */
        void setTriggerSlot (int bandIndex, int slot, int triggerIndex) noexcept;

        /** Audio thread. Returns true if the buffer was changed. */
        bool process (juce::AudioBuffer<float>& buffer, int numChannels, bool bypassFixes, float extraGainDb, BridgeMemory& mem) noexcept;

        bool isIdle() const noexcept { return idle.load (std::memory_order_relaxed); }

    private:
        struct Pending { FixSettings settings; float glideSeconds = 1.0f; uint32_t serial = 0; };

        struct BandRt
        {
            bool used = false, active = false;
            FixBand target {};
            int settingsIndex = -1;
            float curFreq = 1000, curGain = 0, curQ = 1;
            float startFreq = 1000, startGain = 0, startQ = 1;
            int glideLeft = 0, glideTotal = 0;
            float duck = 0.0f, lastEffGain = 1000.0f, lastFreq = -1.0f;
            BiquadCoeffs coeffs;
            BiquadState st[2];
        };

        void applyPending (bool bypass) noexcept;
        void retarget (bool bypass, int glideSamples) noexcept;
        void updateBand (BandRt&, BridgeMemory& mem) noexcept;

        double sr = 48000.0;

        std::atomic<uint32_t> pendingSeq { 0 };
        Pending pending;                       // written under pendingSeq
        uint32_t seenSerial = 0;
        uint32_t writeSerial = 0;

        FixSettings desired {};                // audio-thread copy of the latest settings
        bool lastBypass = false;
        float lastExtraGain = 0.0f;
        std::array<BandRt, 2 * kMaxFixBands> bands {};

        float levelCur = 0, levelStart = 0, levelTarget = 0;
        int levelGlideLeft = 0, levelGlideTotal = 0;

        std::array<std::atomic<int>, kMaxFixBands> trigSlot {};
        std::array<std::atomic<int>, kMaxFixBands> trigIndex {};

        std::atomic<bool> idle { true };
        juce::SpinLock writeLock; // only between non-audio threads
    };
}
