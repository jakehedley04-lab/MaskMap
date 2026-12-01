#include "FixEq.h"

namespace maskmap
{
    void FixEq::prepare (double sampleRate)
    {
        sr = sampleRate > 0 ? sampleRate : 48000.0;
        for (auto& b : bands) { b.st[0].reset(); b.st[1].reset(); b.lastEffGain = 1000.0f; b.lastFreq = -1; }
        for (auto& t : trigSlot) t.store (-1);
        for (auto& t : trigIndex) t.store (0);
    }

    void FixEq::setTargets (const FixSettings& s, float glideSeconds)
    {
        const juce::SpinLock::ScopedLockType sl (writeLock);
        const auto seq = pendingSeq.load (std::memory_order_relaxed);
        pendingSeq.store (seq + 1, std::memory_order_relaxed);
        std::atomic_thread_fence (std::memory_order_release);
        pending.settings = s;
        pending.glideSeconds = glideSeconds;
        pending.serial = ++writeSerial;
        std::atomic_thread_fence (std::memory_order_release);
        pendingSeq.store (seq + 2, std::memory_order_release);
        idle.store (false);
    }

    void FixEq::setTriggerSlot (int bandIndex, int slot, int k) noexcept
    {
        if (bandIndex < 0 || bandIndex >= kMaxFixBands) return;
        trigIndex[(size_t) bandIndex].store (k);
        trigSlot[(size_t) bandIndex].store (slot);
    }

    void FixEq::applyPending (bool bypass) noexcept
    {
        const auto s1 = pendingSeq.load (std::memory_order_acquire);
        if (s1 & 1u) return;
        if (pending.serial == seenSerial) return;   // cheap check (may race; verified below)

        Pending copy;
        std::memcpy ((void*) &copy, (const void*) &pending, sizeof (Pending));
        std::atomic_thread_fence (std::memory_order_acquire);
        if (pendingSeq.load (std::memory_order_relaxed) != s1) return; // try next block

        seenSerial = copy.serial;
        desired = copy.settings;
        retarget (bypass, (int) (copy.glideSeconds * sr));
    }

    void FixEq::retarget (bool bypass, int glideSamples) noexcept
    {
        // Everything not in the new settings glides back to 0 dB.
        for (auto& b : bands)
            if (b.used) { b.settingsIndex = -1; b.target.gainDb = 0.0f; if (b.target.isLowCut()) b.target.freq = 10.0f; }

        for (int i = 0; i < desired.numBands; ++i)
        {
            FixBand t = desired.bands[i];
            if (bypass) { t.gainDb = 0.0f; if (t.isLowCut()) t.freq = 10.0f; }

            BandRt* match = nullptr;
            for (auto& b : bands)
                if (b.used && b.target.type == t.type && std::strncmp (b.target.key, t.key, sizeof (t.key)) == 0)
                    { match = &b; break; }

            if (match == nullptr)
            {
                if (! t.isActive()) continue;
                for (auto& b : bands)
                    if (! b.used) { match = &b; break; }
                if (match == nullptr) continue;

                match->used = true;
                match->curFreq = t.isLowCut() ? 10.0f : t.freq;
                match->curGain = 0.0f;
                match->curQ = t.q;
                match->st[0].reset(); match->st[1].reset();
                match->duck = 0.0f; match->lastEffGain = 1000.0f; match->lastFreq = -1.0f;
            }

            match->target = t;
            match->settingsIndex = i;
        }

        for (auto& b : bands)
        {
            if (! b.used) continue;
            b.startFreq = b.curFreq; b.startGain = b.curGain; b.startQ = b.curQ;
            b.glideTotal = b.glideLeft = std::max (0, glideSamples);
            if (b.glideTotal == 0) { b.curFreq = b.target.freq; b.curGain = b.target.gainDb; b.curQ = b.target.q; b.lastEffGain = 1000.0f; }
            b.active = true;
        }

        levelStart = levelCur;
        levelTarget = bypass ? 0.0f : desired.volumeDb + desired.makeupDb;
        levelTarget += lastExtraGain;
        levelGlideTotal = levelGlideLeft = std::max (0, glideSamples);
        if (levelGlideTotal == 0) levelCur = levelTarget;
    }

    void FixEq::updateBand (BandRt& b, BridgeMemory& mem) noexcept
    {
        if (b.glideLeft > 0)
        {
            b.glideLeft = std::max (0, b.glideLeft - chunk);
            const float t = 1.0f - (float) b.glideLeft / (float) std::max (1, b.glideTotal);
            b.curGain = b.startGain + (b.target.gainDb - b.startGain) * t;
            b.curQ = b.startQ + (b.target.q - b.startQ) * t;
            b.curFreq = b.startFreq * std::pow (b.target.freq / std::max (1.0f, b.startFreq), t);
            if (b.glideLeft == 0) { b.curGain = b.target.gainDb; b.curFreq = b.target.freq; b.curQ = b.target.q; }
        }

        float eff = b.curGain;
        if (b.target.isDynamic())
        {
            float amount = 0.0f;
            const int idx = b.settingsIndex;
            if (idx >= 0)
            {
                const int slot = trigSlot[(size_t) idx].load (std::memory_order_relaxed);
                const int k = trigIndex[(size_t) idx].load (std::memory_order_relaxed);
                if (slot >= 0 && slot < kMaxSlots && k >= 0 && k < kMaxTriggers)
                {
                    const float env = mem.slots[slot].triggerEnvDb[k].load (std::memory_order_relaxed);
                    amount = std::clamp ((env - b.target.thresholdDb) / 6.0f, 0.0f, 1.0f);
                }
            }
            // ~8 ms attack, ~100 ms release (B5)
            const float att = 1.0f - std::exp (-(float) chunk / (0.008f * (float) sr));
            const float rel = 1.0f - std::exp (-(float) chunk / (0.100f * (float) sr));
            b.duck += (amount - b.duck) * (amount > b.duck ? att : rel);
            if (b.duck < 1.0e-4f) b.duck = 0.0f;
            eff = b.curGain * b.duck;
        }

        if (std::abs (eff - b.lastEffGain) > 0.02f || b.curFreq != b.lastFreq)
        {
            switch (b.target.getType())
            {
                case FixType::LowShelf:  b.coeffs = design::lowShelf (sr, b.curFreq, 0.707, eff); break;
                case FixType::HighShelf: b.coeffs = design::highShelf (sr, b.curFreq, 0.707, eff); break;
                case FixType::LowCut:    b.coeffs = design::highPass (sr, b.curFreq, 0.707); break;
                default:                 b.coeffs = design::peak (sr, b.curFreq, b.curQ, eff); break;
            }
            b.lastEffGain = eff;
            b.lastFreq = b.curFreq;
        }

        // Finished gliding back to nothing: switch the band off completely.
        const bool atZero = b.target.isLowCut() ? (b.curFreq <= 10.5f) : (std::abs (b.curGain) < 1.0e-6f);
        if (b.glideLeft == 0 && atZero && (! b.target.isDynamic() || b.duck == 0.0f) && ! b.target.isActive())
        {
            b.active = false;
            b.used = false;
            b.st[0].reset(); b.st[1].reset();
        }
    }

    bool FixEq::process (juce::AudioBuffer<float>& buffer, int numChannels, bool bypass, float extraGainDb, BridgeMemory& mem) noexcept
    {
        if (bypass != lastBypass || std::abs (extraGainDb - lastExtraGain) > 1.0e-4f)
        {
            lastBypass = bypass;
            lastExtraGain = extraGainDb;
            retarget (bypass, (int) (0.03 * sr)); // quick, click-free switch (Before/After, Fixes off)
        }
        applyPending (bypass);

        bool anyBand = false;
        for (auto& b : bands) anyBand = anyBand || b.used;
        const bool levelMoving = levelGlideLeft > 0 || std::abs (levelCur) > 1.0e-6f;

        if (! anyBand && ! levelMoving)
        {
            levelCur = 0.0f;
            idle.store (true, std::memory_order_relaxed);
            return false; // untouched: bit-identical
        }
        idle.store (false, std::memory_order_relaxed);

        const int n = buffer.getNumSamples();
        const int chans = std::min (numChannels, std::min (buffer.getNumChannels(), 2));

        for (int start = 0; start < n; start += chunk)
        {
            const int len = std::min (chunk, n - start);

            for (auto& b : bands)
            {
                if (! b.used) continue;
                updateBand (b, mem);
                if (! b.used) continue;
                for (int ch = 0; ch < chans; ++ch)
                    b.st[ch].processBlock (b.coeffs, buffer.getWritePointer (ch, start), len);
            }

            const float g0 = dbToGain (levelCur);
            if (levelGlideLeft > 0)
            {
                levelGlideLeft = std::max (0, levelGlideLeft - len);
                const float t = 1.0f - (float) levelGlideLeft / (float) std::max (1, levelGlideTotal);
                levelCur = levelStart + (levelTarget - levelStart) * t;
                if (levelGlideLeft == 0) levelCur = levelTarget;
            }
            const float g1 = dbToGain (levelCur);
            if (g0 != 1.0f || g1 != 1.0f)
                for (int ch = 0; ch < chans; ++ch)
                    buffer.applyGainRamp (ch, start, len, g0, g1);
        }
        return true;
    }
}
