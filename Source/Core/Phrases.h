#pragma once

#include <juce_core/juce_core.h>
#include "Instruments.h"

// Casual, human-sounding wording for verdicts. Each situation has several
// phrasings; which one is used depends on a per-session seed and the
// verdict, so wording varies but doesn't flicker while you watch.
namespace maskmap::phrases
{
    void setSessionSeed (uint32_t seed);

    /** severity: 1 = slightly, 2 = clearly, 3 = way */
    juce::String tonal (int summaryBand, bool over, int severity);
    juce::String allBalanced();

    struct ClashInfo
    {
        juce::String nameA, nameB;       // A = the one being covered (protected), B = the one covering
        Instrument kindA = Instrument::Unknown, kindB = Instrument::Unknown;
        juce::String rangeText;          // "60-90 Hz"
        bool intermittent = false;
        juce::StringArray sections;      // where it happens (capture mode)
    };
    juce::String clash (const ClashInfo&);

    juce::String masked (const juce::String& protectedName, const juce::StringArray& maskerNames, const juce::String& freqText);
    juce::String tooQuiet (const juce::String& protectedName, const juce::String& freqText);

    juce::String culprits (const juce::StringArray& namesWithPercent);   // "It's mostly the Piano (42%) and Pad (18%)."
    juce::String joinNames (const juce::StringArray& names);            // "Piano, Rhythm Gtr and Pad"

    juce::String noSendsHint();
}
