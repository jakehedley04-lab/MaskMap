#pragma once

#include <cstdint>
#include <cstring>
#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>
#include "Bands.h"

// The fix-EQ settings of one track. Plain data (no pointers), so it can live
// in shared memory and be copied between threads and processes.
namespace maskmap
{
    constexpr int kMaxFixBands = 8;
    constexpr float kMaxCutDb = -6.0f, kMaxBoostDb = 3.0f;

    enum class FixType : int32_t { Bell = 0, LowShelf = 1, HighShelf = 2, LowCut = 3, DynamicBell = 4 };

    struct FixBand
    {
        int32_t type = 0;
        float freq = 1000.0f;
        float gainDb = 0.0f;       // for DynamicBell: the full ducking depth
        float q = 1.0f;
        char key[32] {};           // what this band is for (used to adjust it next round)
        char triggerUuid[40] {};   // DynamicBell: the track whose sound triggers the duck
        float triggerFreq = 0.0f;
        float thresholdDb = -40.0f;

        FixType getType() const noexcept { return (FixType) type; }
        bool isDynamic() const noexcept  { return getType() == FixType::DynamicBell; }
        bool isLowCut() const noexcept   { return getType() == FixType::LowCut; }
        bool isActive() const noexcept   { return isLowCut() ? freq > 10.5f : std::abs (gainDb) > 0.001f; }
        juce::String getKey() const      { return juce::String::fromUTF8 (key); }
        juce::String getTrigger() const  { return juce::String::fromUTF8 (triggerUuid); }
        void setKey (const juce::String& k)      { std::memset (key, 0, sizeof (key)); k.copyToUTF8 (key, sizeof (key)); }
        void setTrigger (const juce::String& u)  { std::memset (triggerUuid, 0, sizeof (triggerUuid)); u.copyToUTF8 (triggerUuid, sizeof (triggerUuid)); }
    };

    struct FixSettings
    {
        int32_t numBands = 0;
        FixBand bands[kMaxFixBands] {};
        float volumeDb = 0.0f;   // "Balance volumes"
        float makeupDb = 0.0f;   // level top-up after EQ cuts

        bool isEmpty() const noexcept
        {
            if (std::abs (volumeDb) > 0.001f || std::abs (makeupDb) > 0.001f) return false;
            for (int i = 0; i < numBands; ++i) if (bands[i].isActive()) return false;
            return true;
        }

        bool hasEq() const noexcept
        {
            for (int i = 0; i < numBands; ++i) if (bands[i].isActive()) return true;
            return false;
        }

        int findBand (const juce::String& key) const
        {
            for (int i = 0; i < numBands; ++i) if (bands[i].getKey() == key) return i;
            return -1;
        }

        /** Response of the static part (plus dynamic bands at 'dynamicFraction'
            of their depth) at a frequency, in dB, including volume + makeup. */
        float responseDb (float freq, float dynamicFraction = 0.0f, bool includeLevel = true) const;

        /** Response at the 31 band centres. */
        BandArray responseAtBands (float dynamicFraction = 0.0f, bool includeLevel = true) const;

        /** Plain-English lines, e.g. "-2.5 dB at 300 Hz, wide cut". */
        juce::StringArray describe (const std::function<juce::String (const juce::String& uuid)>& nameForUuid = {}) const;

        juce::ValueTree toValueTree() const;
        static FixSettings fromValueTree (const juce::ValueTree&);

        bool operator== (const FixSettings& o) const noexcept { return std::memcmp (this, &o, sizeof (FixSettings)) == 0; }
        bool operator!= (const FixSettings& o) const noexcept { return ! operator== (o); }
    };

    juce::String fixTypeName (FixType t);
}
