#pragma once

#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>
#include <array>

namespace mm
{
constexpr int kNumEqBands = 8;
constexpr float kRecommendedMaxGainDb = 6.0f;

enum class BandType { Bell = 0, LowShelf, HighShelf, LowCut, HighCut, DynamicBell };

const juce::StringArray& bandTypeNames();
inline bool isCutType (BandType t) { return t == BandType::LowCut || t == BandType::HighCut; }

struct EqBand
{
    bool on = false;
    BandType type = BandType::Bell;
    float freq = 1000.0f;
    float gain = 0.0f;       // dB; for dynamic bells this is the maximum (amount)
    float q = 0.9f;
    float threshold = -30.0f; // dynamic bells only (dB)
    bool recommended = false; // set by the Recommended button (vs. added/edited by hand)
    juce::String triggerId;   // dynamic bell side-chain: persistent id of the trigger Send ("" = self)
    juce::String triggerName; // for display

    bool isActive() const { return on && (isCutType (type) || std::abs (gain) > 0.01f); }
    bool approxEquals (const EqBand& o) const;
};

struct EqSettings
{
    std::array<EqBand, kNumEqBands> bands {};

    bool isFlat() const;
    int numActive() const;
    bool approxEquals (const EqSettings& o) const;

    juce::ValueTree toValueTree (const juce::Identifier& type) const;
    static EqSettings fromValueTree (const juce::ValueTree&);

    /** Plain words, e.g. "Cut 2 dB at 300 Hz (wide), boost 1.5 dB at 3 kHz". */
    juce::String describe() const;
};

juce::String describeBand (const EqBand&);
} // namespace mm
