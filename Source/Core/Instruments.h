#pragma once

#include <juce_core/juce_core.h>
#include "Bands.h"

namespace maskmap
{
    enum class Instrument
    {
        Unknown, Kick, Snare, HiHat, Cymbals, Drums, Percussion, Bass,
        LeadVocal, BackingVocal, Guitar, Piano, Keys, Synth, Lead, Pad, Strings, Brass, FX
    };

    /** Guess the instrument from the track name ("Kick In", "Lead Vox"...). */
    Instrument instrumentFromName (const juce::String& name);

    /** If the name didn't tell us, use the spectrum for a rough family. */
    Instrument refineFromSpectrum (Instrument fromName, const BandArray& averageDb);

    int  importance (Instrument);            // higher = protect more
    bool isProtected (Instrument);           // vocals and leads: only small changes
    bool isLowEnd (Instrument);              // kick / bass
    bool isVocal (Instrument);
    bool isHarmonic (Instrument);            // chords: guitar, piano, keys, synth, pad, strings
    juce::String instrumentFamilyName (Instrument);  // "vocals", "guitars", ...
}
