#include "Instruments.h"
#include "Dsp.h"

namespace maskmap
{
    static bool hasWord (const juce::String& n, std::initializer_list<const char*> words)
    {
        for (auto* w : words)
        {
            const juce::String word (w);
            int idx = n.indexOf (word);
            while (idx >= 0)
            {
                const bool startOk = idx == 0 || ! juce::CharacterFunctions::isLetter (n[idx - 1]);
                const bool endOk = idx + word.length() >= n.length() || ! juce::CharacterFunctions::isLetter (n[idx + word.length()]);
                if (startOk && (endOk || word.length() >= 4)) return true;
                idx = n.indexOf (idx + 1, word);
            }
        }
        return false;
    }

    Instrument instrumentFromName (const juce::String& raw)
    {
        const auto n = raw.toLowerCase().replaceCharacters ("_-.", "   ");
        if (n.isEmpty()) return Instrument::Unknown;

        if (hasWord (n, { "kick", "kik", "bd", "bass drum", "bassdrum" }))                            return Instrument::Kick;
        if (hasWord (n, { "backing", "bv", "bvs", "bgv", "bgvs", "harmony", "harm", "choir", "double", "dbl", "adlib", "ad lib", "oohs", "aahs" }))
            return Instrument::BackingVocal;
        if (hasWord (n, { "vocal", "vox", "voc", "vocals", "voice", "singer", "rap", "verse vox", "lead vox" })) return Instrument::LeadVocal;
        if (hasWord (n, { "bass", "sub", "808", "subbass" }))                                         return Instrument::Bass;
        if (hasWord (n, { "snare", "snr", "sd", "clap", "rim" }))                                     return Instrument::Snare;
        if (hasWord (n, { "hat", "hats", "hh", "hihat", "hi hat" }))                                  return Instrument::HiHat;
        if (hasWord (n, { "cym", "cymbal", "ride", "crash", "overhead", "overheads", "oh", "ohs" }))  return Instrument::Cymbals;
        if (hasWord (n, { "perc", "shaker", "tamb", "conga", "bongo", "tom", "toms" }))               return Instrument::Percussion;
        if (hasWord (n, { "drum", "drums", "kit", "room", "loop", "beat" }))                          return Instrument::Drums;
        if (hasWord (n, { "gtr", "guitar", "git", "acoustic", "strat", "les paul" }))                 return Instrument::Guitar;
        if (hasWord (n, { "piano", "pno", "rhodes", "wurli", "grand" }))                              return Instrument::Piano;
        if (hasWord (n, { "keys", "key", "organ", "clav", "epiano", "ep", "chords", "chord" }))       return Instrument::Keys;
        if (hasWord (n, { "pad", "pads", "atmos", "drone", "texture" }))                              return Instrument::Pad;
        if (hasWord (n, { "string", "strings", "violin", "cello", "viola", "orch" }))                 return Instrument::Strings;
        if (hasWord (n, { "brass", "horn", "horns", "trumpet", "sax", "trombone" }))                  return Instrument::Brass;
        if (hasWord (n, { "lead", "melody", "hook" }))                                                return Instrument::Lead;
        if (hasWord (n, { "synth", "syn", "arp", "pluck", "saw" }))                                   return Instrument::Synth;
        if (hasWord (n, { "fx", "sfx", "riser", "sweep", "impact", "noise", "whoosh" }))              return Instrument::FX;
        return Instrument::Unknown;
    }

    Instrument refineFromSpectrum (Instrument fromName, const BandArray& db)
    {
        if (fromName != Instrument::Unknown) return fromName;
        double low = 0, total = 0;
        for (int b = 0; b < kNumBands; ++b)
        {
            const double p = (db[(size_t) b] <= kMinDb + 1.0f ? 0.0 : dbToPower (db[(size_t) b]));
            total += p;
            if (bandCentres()[(size_t) b] < 160.0f) low += p;
        }
        if (total > 0 && low / total > 0.6) return Instrument::Bass; // mostly low end: treat as bass-like
        return Instrument::Unknown;
    }

    int importance (Instrument i)
    {
        switch (i)
        {
            case Instrument::LeadVocal:    return 10;
            case Instrument::Kick:         return 8;
            case Instrument::Lead:         return 7;
            case Instrument::Snare:        return 7;
            case Instrument::Bass:         return 7;
            case Instrument::BackingVocal: return 5;
            case Instrument::Drums:        return 5;
            case Instrument::Piano:
            case Instrument::Guitar:
            case Instrument::Keys:
            case Instrument::Synth:
            case Instrument::Brass:        return 4;
            case Instrument::Strings:
            case Instrument::HiHat:
            case Instrument::Cymbals:
            case Instrument::Percussion:   return 3;
            case Instrument::Pad:          return 2;
            case Instrument::FX:           return 1;
            case Instrument::Unknown:
            default:                       return 3;
        }
    }

    bool isProtected (Instrument i) { return i == Instrument::LeadVocal || i == Instrument::Lead; }
    bool isLowEnd (Instrument i)    { return i == Instrument::Kick || i == Instrument::Bass; }
    bool isVocal (Instrument i)     { return i == Instrument::LeadVocal || i == Instrument::BackingVocal; }
    bool isHarmonic (Instrument i)
    {
        return i == Instrument::Guitar || i == Instrument::Piano || i == Instrument::Keys || i == Instrument::Synth
            || i == Instrument::Pad || i == Instrument::Strings || i == Instrument::Brass;
    }

    juce::String instrumentFamilyName (Instrument i)
    {
        switch (i)
        {
            case Instrument::LeadVocal:
            case Instrument::BackingVocal: return "vocals";
            case Instrument::Guitar:       return "guitars";
            case Instrument::Piano:
            case Instrument::Keys:         return "keys";
            case Instrument::Synth:
            case Instrument::Lead:         return "synths";
            case Instrument::Pad:          return "pads";
            case Instrument::Kick:         return "kick";
            case Instrument::Bass:         return "bass";
            default:                       return "tracks";
        }
    }
}
