#include "Instruments.h"

namespace mm
{
static bool hasWord (const juce::StringArray& words, std::initializer_list<const char*> options)
{
    for (auto& w : words)
        for (auto* o : options)
            if (w == o)
                return true;
    return false;
}

static bool containsAny (const juce::String& s, std::initializer_list<const char*> options)
{
    for (auto* o : options)
        if (s.contains (o))
            return true;
    return false;
}

Instrument classifyByName (const juce::String& nameIn)
{
    const auto name = nameIn.toLowerCase();
    juce::String cleaned;
    for (auto c : name)
        cleaned << (juce::CharacterFunctions::isLetterOrDigit (c) ? juce::String::charToString (c) : juce::String (" "));
    auto words = juce::StringArray::fromTokens (cleaned, " ", "");
    words.removeEmptyStrings();

    if (containsAny (name, { "kick", "bass drum", "bassdrum" }) || hasWord (words, { "bd", "kik", "kck" }))
        return Instrument::Kick;
    if (containsAny (name, { "snare", "clap", "rim" }) || hasWord (words, { "sn", "snr" }))
        return Instrument::Snare;
    if (containsAny (name, { "hihat", "hi-hat", "hi hat", "hat", "cymbal", "ride", "crash", "shaker", "tamb" }) || hasWord (words, { "hh", "oh", "overheads" }))
        return Instrument::HiHat;
    if (containsAny (name, { "808", "bass", "sub" }) || hasWord (words, { "bs" }))
        return Instrument::Bass;
    if (containsAny (name, { "backing", "harmony", "harmonies", "choir", "bgv", "double" }) || hasWord (words, { "bv", "bvs", "bvox", "bg", "dbl" }))
        return Instrument::BackingVocal;
    if (containsAny (name, { "vocal", "vox", "voice", "sing", "rap", "verse vox" }) || hasWord (words, { "voc", "vocs", "lv", "ld", "adlib", "adlibs" }))
        return Instrument::LeadVocal;
    if (containsAny (name, { "guitar", "gtr", "git", "acoustic", "strat", "tele" }) || hasWord (words, { "eg", "ag", "gt" }))
        return Instrument::Guitar;
    if (containsAny (name, { "piano", "pno" }))
        return Instrument::Piano;
    if (containsAny (name, { "chord", "chrd", "stab" }))
        return Instrument::Chords;
    if (containsAny (name, { "keys", "key", "rhodes", "organ", "wurli", "epiano", "e-piano", "clav", "b3" }) || hasWord (words, { "ep", "kbd" }))
        return Instrument::Keys;
    if (containsAny (name, { "pad", "atmos", "drone", "texture" }))
        return Instrument::Pad;
    if (containsAny (name, { "string", "violin", "viola", "cello", "orch" }) || hasWord (words, { "str", "strs" }))
        return Instrument::Strings;
    if (containsAny (name, { "brass", "horn", "trumpet", "trombone", "sax", "tpt" }))
        return Instrument::Brass;
    if (containsAny (name, { "lead", "pluck", "arp", "melody", "hook" }))
        return Instrument::Lead;
    if (containsAny (name, { "synth", "saw", "poly" }))
        return Instrument::Synth;
    if (containsAny (name, { "tom", "perc", "drum", "kit", "loop", "beat", "conga", "bongo" }))
        return Instrument::Drums;
    if (containsAny (name, { "fx", "riser", "sweep", "impact", "noise" }))
        return Instrument::FX;
    return Instrument::Unknown;
}

Instrument classifyTrack (const juce::String& name, const BandArray& avgDb)
{
    auto byName = classifyByName (name);
    if (byName != Instrument::Unknown)
        return byName;

    // Spectral centroid in log-frequency terms; only make a guess when it's very clear.
    double sumP = 0, sumLog = 0;
    for (int b = 0; b < kNumBands; ++b)
    {
        const auto p = dbToPower (avgDb[(size_t) b]);
        sumP += p;
        sumLog += p * std::log2 (bandCentres()[(size_t) b]);
    }
    if (sumP <= 1e-12)
        return Instrument::Unknown;
    const double centroid = std::pow (2.0, sumLog / sumP);
    if (centroid < 110.0)
        return Instrument::Bass;
    if (centroid > 7000.0)
        return Instrument::HiHat;
    return Instrument::Unknown;
}

bool isVocal (Instrument i) { return i == Instrument::LeadVocal || i == Instrument::BackingVocal; }
bool isLowEnd (Instrument i) { return i == Instrument::Kick || i == Instrument::Bass; }
bool isGuitar (Instrument i) { return i == Instrument::Guitar; }

bool isHarmonic (Instrument i)
{
    switch (i)
    {
        case Instrument::Guitar: case Instrument::Piano: case Instrument::Keys: case Instrument::Chords:
        case Instrument::Pad: case Instrument::Synth: case Instrument::Strings: case Instrument::Brass:
            return true;
        default:
            return false;
    }
}

const char* instrumentName (Instrument i)
{
    switch (i)
    {
        case Instrument::Kick: return "kick";
        case Instrument::Snare: return "snare";
        case Instrument::HiHat: return "hats/cymbals";
        case Instrument::Drums: return "drums";
        case Instrument::Bass: return "bass";
        case Instrument::LeadVocal: return "vocal";
        case Instrument::BackingVocal: return "backing vocal";
        case Instrument::Guitar: return "guitar";
        case Instrument::Piano: return "piano";
        case Instrument::Keys: return "keys";
        case Instrument::Chords: return "chords";
        case Instrument::Pad: return "pad";
        case Instrument::Synth: return "synth";
        case Instrument::Strings: return "strings";
        case Instrument::Brass: return "brass";
        case Instrument::Lead: return "lead";
        case Instrument::FX: return "fx";
        case Instrument::Unknown: break;
    }
    return "track";
}

int protectPriority (Instrument i)
{
    switch (i)
    {
        case Instrument::LeadVocal: return 10;
        case Instrument::Kick: return 9;
        case Instrument::Snare: return 8;
        case Instrument::Bass: return 7;
        case Instrument::Lead: return 6;
        case Instrument::BackingVocal: return 5;
        case Instrument::Brass: return 4;
        case Instrument::Guitar: case Instrument::Piano: case Instrument::Keys: return 3;
        case Instrument::Strings: case Instrument::Synth: case Instrument::Chords: return 2;
        case Instrument::HiHat: case Instrument::Drums: return 2;
        case Instrument::Pad: case Instrument::FX: return 1;
        case Instrument::Unknown: break;
    }
    return 2;
}
} // namespace mm
