#pragma once

#include "EqDesign.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>

namespace mm
{
/** Lock-free single-writer / single-reader "latest value wins" triple buffer. */
template <typename T>
class TripleBuffer
{
public:
    T& getWriteBuffer() noexcept { return buffers[(size_t) back]; }
    void publish() noexcept
    {
        const int old = state.exchange (back | 4, std::memory_order_acq_rel);
        back = old & 3;
    }
    /** Reader: returns true if a newer value was swapped in. */
    bool consume() noexcept
    {
        if ((state.load (std::memory_order_acquire) & 4) == 0)
            return false;
        const int old = state.exchange (front, std::memory_order_acq_rel);
        front = old & 3;
        return true;
    }
    const T& getReadBuffer() const noexcept { return buffers[(size_t) front]; }

private:
    std::array<T, 3> buffers {};
    std::atomic<int> state { 1 };
    int back = 0, front = 2;
};

/** Side-chain levels published by a Send's audio thread (one-pole smoothed peaks, dBFS). */
struct TriggerLevels
{
    std::atomic<float> lowDb { -120.0f };   // below ~150 Hz
    std::atomic<float> fullDb { -120.0f };  // full band
};

struct EqCoeffSnapshot
{
    std::array<BiquadCoeffs, kNumEqBands> c {};
    std::array<juce::uint8, kNumEqBands> mode {};      // 0 = off, 1 = static, 2 = dynamic
    std::array<float, kNumEqBands> dynGainDb {};
    std::array<float, kNumEqBands> dynThreshDb {};
    std::array<const TriggerLevels*, kNumEqBands> trigger {};
    std::array<bool, kNumEqBands> triggerLow {};
    bool anyActive = false;
};

/** Zero-latency minimum-phase IIR EQ (8 bands, TDF-II biquads in double precision).
    - Coefficients are computed off the audio thread and handed over through a triple buffer.
    - Coefficient changes are ramped over 20 ms; pass-through / flat <-> active crossfades over 20 ms.
    - When flat or in pass-through (after the fade) the buffer is left untouched (bit-identical, ~0 CPU). */
class EqProcessor
{
public:
    static constexpr int kMaxChannels = 8;

    void prepare (double sampleRate, int maxBlockSize, int numChannels);

    /** Builds a snapshot for the given settings (any thread, no allocation). */
    static EqCoeffSnapshot makeSnapshot (const EqSettings& eq, double sampleRate,
                                         const std::array<const TriggerLevels*, kNumEqBands>& triggers);

    /** Worker thread: publish new coefficients. */
    void publish (const EqCoeffSnapshot& s) noexcept;

    /** Audio thread (non-realtime rendering only): apply coefficients directly. */
    void setImmediate (const EqCoeffSnapshot& s) noexcept;

    /** Audio thread. bypass = pass-through or Main mode. */
    void process (juce::AudioBuffer<float>& buffer, int numSamples, bool bypass) noexcept;

    bool isProcessing() const noexcept { return running; }
    float getCurrentDynamicGainDb (int band) const noexcept { return dynGainForUi[(size_t) band].load (std::memory_order_relaxed); }

private:
    void takeTarget (const EqCoeffSnapshot& s) noexcept;
    void processChunk (juce::AudioBuffer<float>& buffer, int start, int n, int numCh) noexcept;

    TripleBuffer<EqCoeffSnapshot> mailbox;
    EqCoeffSnapshot target, from;
    std::array<BiquadCoeffs, kNumEqBands> current {};
    double sampleRate = 48000.0;
    int rampTotal = 960, rampPos = 0, fadeLen = 960;
    float mix = 0.0f;
    bool running = false;

    struct State { double z1 = 0, z2 = 0; };
    std::array<std::array<State, kNumEqBands>, kMaxChannels> state {};
    std::array<double, kNumEqBands> dynK {};     // current (g - 1) for dynamic bands
    std::array<double, kNumEqBands> dynEnv {};   // linear envelope of the band-passed signal
    std::array<std::atomic<float>, kNumEqBands> dynGainForUi {};
    double envAttack = 0.0, envRelease = 0.0, kSmooth = 0.0;

    juce::AudioBuffer<float> dry;
    std::array<double, 32 * kMaxChannels> bpScratch {};
};
} // namespace mm
