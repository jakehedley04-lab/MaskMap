#pragma once

#include "Bands.h"
#include "Severity.h"
#include <map>

namespace mm
{
/** All the plain-English wording lives here. Templates use {A}, {B}, {range}, {f}, {g}, {g2}, {pct}, {sections}. */
namespace phrases
{
enum class ClashKind { KickBass, LowEnd, VocalBuried, VocalVocal, SameKind, PadEverything, Generic, Neutral };

/** Number of variants available, and a variant by index (wrapped). */
juce::String balanceHeadline (int summaryBand, bool over, Severity sev, int variant);
juce::String balancePracticalMixBus (int summaryBand, bool over, float diffDb, int variant);
juce::String balancedEverything (int variant);
juce::String clashHeadline (ClashKind kind, int variant);
juce::String intermittentHeadline (bool haveSections, int variant);
juce::String maskedHeadline (int variant);
juce::String noSendsHint();

juce::String fill (juce::String templ, const std::map<juce::String, juce::String>& values);
juce::String capitaliseFirst (const juce::String&);
juce::String gainText (float dbMagnitude);          // "2 dB", "1.5 dB"
juce::String gainRangeText (float dbMagnitude);     // "2-3 dB"
juce::String sectionsText (const juce::StringArray& names); // "choruses", "verse 2 and the bridge"
} // namespace phrases

/** Picks a stable phrasing per verdict and rotates it each time the verdict newly appears. */
class PhraseRotator
{
public:
    int pick (const juce::String& key);
    void beginPass();
    void endPass();

private:
    std::map<juce::String, int> appearances;
    juce::StringArray previous, current;
};
} // namespace mm
