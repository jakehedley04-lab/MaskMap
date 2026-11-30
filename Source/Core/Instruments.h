#pragma once

#include "Bands.h"

namespace mm
{
enum class Instrument
{
    Unknown = 0, Kick, Snare, HiHat, Drums, Bass, LeadVocal, BackingVocal,
    Guitar, Piano, Keys, Chords, Pad, Synth, Strings, Brass, Lead, FX
};

Instrument classifyByName (const juce::String& trackName);

/** Name first; if the name doesn't tell us, fall back to a few safe spectral guesses. */
Instrument classifyTrack (const juce::String& trackName, const BandArray& avgDb);

bool isVocal (Instrument);
bool isLowEnd (Instrument);     // kick, bass
bool isHarmonic (Instrument);   // guitars, piano, keys, chords, pads, synths, strings
bool isGuitar (Instrument);
const char* instrumentName (Instrument);

/** Higher = more important to protect (the other track is the one that gets cut). */
int protectPriority (Instrument);
} // namespace mm
