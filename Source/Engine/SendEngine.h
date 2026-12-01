#pragma once

#include <atomic>
#include <functional>
#include <juce_audio_basics/juce_audio_basics.h>
#include "../Core/AnalysisThread.h"
#include "../Core/Bands.h"
#include "../Core/FixTypes.h"
#include "../Comms/Registry.h"
#include "Common.h"
#include "FixEq.h"

namespace maskmap
{
    /** Everything a MaskMap instance does in Send mode (Part B):
        - streams the track's 1/3-octave band levels to the Main,
        - applies the fixes the Main sends (fix EQ, volume),
        - publishes "trigger" envelopes for other tracks' dynamic EQ. */
    class SendEngine final : public AnalysisClient
    {
    public:
        struct Host
        {
            std::function<juce::String()> trackName;
            std::function<std::optional<juce::Colour>()> trackColour;
            std::function<void()> fixesChanged;   // called from the background thread
        };

        explicit SendEngine (Host host);
        ~SendEngine() override;

        // Message thread
        void prepare (double sampleRate, int maxBlock);
        void activate();                    // join the registry
        void deactivate();                  // leave it (fixes stay in this instance)
        bool isActive() const noexcept { return active.load(); }

        void setUuid (const juce::String& id) { const juce::ScopedLock sl (dataLock); uuid = id; }
        juce::String getUuid() const        { const juce::ScopedLock sl (dataLock); return uuid; }

        /** Restore saved fixes instantly (no glide). */
        void restoreFixes (const FixSettings& fx);
        FixSettings getFixes() const        { const juce::ScopedLock sl (dataLock); return fixes; }

        enum class Status { connected, noMain, notConnected };
        Status getStatus() const noexcept   { return (Status) status.load(); }
        bool isActivityOn() const noexcept  { return activityOn.load(); }

        // Audio thread
        void processAudio (juce::AudioBuffer<float>& buffer, int numChannels, const PlayInfo& play, bool localFixesOn) noexcept;
        void noteBypassed() noexcept;

        // Debug readout
        std::atomic<int64_t> framesSent { 0 }, framesSkippedSilent { 0 };

        // Background thread
        void runAnalysis() override;

        int getSlot() const noexcept { return slot.load(); }

    private:
        void analyseSamples (int count);
        void emitFrame (bool silent);
        void publishTriggers (const float* mono, int n) noexcept;

        Host host;
        mutable juce::CriticalSection dataLock; // never used on the audio thread
        juce::String uuid;
        FixSettings fixes;
        uint32_t lastFixVersion = 0;

        std::atomic<bool> active { false };
        std::atomic<int> slot { -1 };
        uint64_t token = Registry::makeToken();
        std::atomic<int> status { (int) Status::notConnected };

        // audio thread -> background
        SampleFifo fifo;
        std::vector<float> monoScratch;
        std::atomic<int64_t> skippedSamples { 0 }, pushedSamples { 0 };
        std::atomic<double> blockTimeline { 0.0 };
        std::atomic<int64_t> blockStartTotal { 0 };
        std::atomic<bool> playing { false }, signalSeen { false }, activityOn { false };
        int64_t audioTotal = 0;

        FixEq eq;

        // trigger publishing (audio thread)
        std::array<float, kMaxTriggers> trigFreqCached {};
        std::array<BiquadCoeffs, kMaxTriggers> trigCoeffs {};
        std::array<BiquadState, kMaxTriggers> trigState1 {}, trigState2 {};
        std::array<float, kMaxTriggers> trigEnv {};

        // background analysis state
        juce::CriticalSection analysisLock;
        double sampleRate = 48000.0, analysisRate = 48000.0;
        int decimation = 1;
        Decimator2 dec1, dec2;
        std::vector<float> pullBuf, analysisBuf, fftScratch;
        int analysisFill = 0;
        std::array<double, kNumBands> powerSum {};
        int fftCount = 0;
        int64_t consumedTotal = 0, frameStartTotal = 0;
        int64_t lastSkipped = 0;
        juce::String lastIdName, lastIdUuid; std::optional<juce::Colour> lastIdColour; bool idWritten = false;
        int activityHold = 0;
    };
}
