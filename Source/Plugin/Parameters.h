#pragma once

#include "../Eq/EqTypes.h"
#include <juce_audio_processors/juce_audio_processors.h>

namespace mm::params
{
juce::String bandId (int band, const char* what); // e.g. "b1_freq"
inline const char* passthroughId = "passthrough";

juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

/** Raw atomic pointers for lock-free reads on the audio / worker threads. */
struct RawParams
{
    struct Band
    {
        std::atomic<float>* on = nullptr;
        std::atomic<float>* type = nullptr;
        std::atomic<float>* freq = nullptr;
        std::atomic<float>* gain = nullptr;
        std::atomic<float>* q = nullptr;
        std::atomic<float>* thresh = nullptr;
    };
    std::array<Band, kNumEqBands> bands {};
    std::atomic<float>* passthrough = nullptr;

    void attach (juce::AudioProcessorValueTreeState&);
    /** Builds the numeric part of the EQ settings (no strings - safe on the audio thread). */
    void read (EqSettings& out) const noexcept;
    bool readPassthrough() const noexcept { return passthrough->load (std::memory_order_relaxed) > 0.5f; }
    /** Fills dest with every raw value (for cheap change detection). */
    void snapshotValues (std::array<float, kNumEqBands * 6 + 1>& dest) const noexcept;
};

/** Writes settings into the parameters (message thread), notifying the host. */
void writeToParameters (juce::AudioProcessorValueTreeState&, const EqSettings&);
void writeBandToParameters (juce::AudioProcessorValueTreeState&, int band, const EqBand&);
void setPassthroughParameter (juce::AudioProcessorValueTreeState&, bool);
} // namespace mm::params
