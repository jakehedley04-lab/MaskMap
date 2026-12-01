#include "Phrases.h"

namespace maskmap::phrases
{
    static uint32_t sessionSeed = 0x1234567u;
    void setSessionSeed (uint32_t s) { sessionSeed = s; }

    static const juce::String& pick (const juce::StringArray& options, const juce::String& key)
    {
        const auto h = (uint32_t) key.hashCode() ^ sessionSeed;
        return options.getReference ((int) ((h * 2654435761u) >> 16) % options.size());
    }

    juce::String joinNames (const juce::StringArray& n)
    {
        if (n.isEmpty()) return {};
        if (n.size() == 1) return n[0];
        juce::String s;
        for (int i = 0; i < n.size() - 1; ++i) s << (i > 0 ? ", " : "") << n[i];
        return s + " and " + n[n.size() - 1];
    }

    static juce::String sev (int s, bool over)
    {
        if (s >= 3) return over ? "way too" : "badly";
        if (s == 2) return over ? "clearly too" : "clearly";
        return over ? "a bit too" : "slightly";
    }

    juce::String tonal (int b, bool over, int s)
    {
        const auto key = juce::String (b) + (over ? "o" : "u") + juce::String (s);
        const juce::String a = sev (s, over);
        juce::StringArray o;

        switch (b)
        {
            case 0: // Sub
                if (over) o = { s >= 3 ? "The sub is way too heavy. The very bottom end is swamping everything." : "There's " + juce::String (s == 1 ? "a bit " : "") + "too much sub. It's rumbling under the whole mix.",
                                "The sub-bass is " + a + " loud. It'll eat headroom and boom on big speakers.",
                                "Too much going on below 60 Hz. The mix feels " + juce::String (s >= 2 ? "bloated" : "a little heavy") + " at the very bottom." };
                else o = { s >= 3 ? "There's basically no sub. It'll sound thin on a big system." : "The sub is " + a + " light compared to the reference.",
                           "Not much weight below 60 Hz. The low end won't hit as hard as the reference.",
                           "The very bottom feels " + juce::String (s >= 2 ? "empty" : "a little light") + ". Where's the sub?" };
                break;
            case 1: // Low
                if (over && s >= 3) o = { "The song's way too low-heavy. The bottom end is swamping everything.",
                                          "It's way too low-heavy. The bass area is drowning the mids.",
                                          "Way too low-heavy around 60-250 Hz. Everything else is getting swamped." };
                else if (over) o = { "The low end is " + a + " heavy.",
                                     "It's " + juce::String (s >= 2 ? "boomy" : "a little boomy") + " around 60-250 Hz. The bass area is overpowering the rest.",
                                     "Too much bass weight. The lows are crowding the mids." };
                else o = { s >= 3 ? "There's literally no low end. Where's the bass?" : "The low end is " + a + " thin.",
                           "It's lacking punch and weight around 60-250 Hz.",
                           "The mix feels " + juce::String (s >= 2 ? "thin" : "a touch light") + " at the bottom compared to the reference." };
                break;
            case 2: // Low-mid
                if (over) o = { "It's sounding " + juce::String (s >= 3 ? "really " : "") + "muddy around 250-500 Hz.",
                                "It's " + juce::String (s >= 2 ? "boxy and muddy" : "a little boxy") + " in the low-mids (250-500 Hz).",
                                "There's a build-up of mud around 300 Hz. It's clouding everything." };
                else o = { "The low-mids are " + a + " scooped. Things lack body and warmth.",
                           "It sounds " + juce::String (s >= 2 ? "thin and hollow" : "a little thin") + " around 250-500 Hz.",
                           "Not enough warmth in the low-mids compared to the reference." };
                break;
            case 3: // Mid
                if (over) o = { "The mids are " + a + " forward. It's starting to sound honky.",
                                "It's " + juce::String (s >= 2 ? "nasal and honky" : "a bit nasal") + " in the mids (500 Hz-2 kHz).",
                                "Too much midrange. Everything's crammed into the middle." };
                else o = { "The mids feel scooped. Things sound hollow and far away.",
                           "The midrange is " + a + " light. Instruments lose their body.",
                           "It sounds " + juce::String (s >= 2 ? "hollow" : "a little hollow") + " in the middle compared to the reference." };
                break;
            case 4: // High-mid
                if (over) o = { "It's getting harsh and fatiguing up top.",
                                "The 2-4 kHz area is " + a + " hot. It'll get tiring to listen to.",
                                "It's " + juce::String (s >= 2 ? "harsh and shouty" : "a bit edgy") + " around 2-4 kHz." };
                else o = { "Things aren't cutting through. The 2-4 kHz area is " + a + " recessed.",
                           "It sounds " + juce::String (s >= 2 ? "soft and distant" : "a bit soft") + ". Not much bite around 2-4 kHz.",
                           "The high-mids are " + a + " low. Vocals and leads lose their edge." };
                break;
            case 5: // Presence
                if (over) o = { "It's getting harsh and fatiguing up top.",
                                "The presence range (4-8 kHz) is " + a + " hot. It's sharp and sibilant.",
                                "Too much bite around 4-8 kHz. It's " + juce::String (s >= 2 ? "piercing" : "a bit spiky") + "." };
                else o = { "Vocals and leads aren't cutting through.",
                           "The presence range is " + a + " low. It sounds a bit veiled.",
                           "Not enough definition around 4-8 kHz compared to the reference." };
                break;
            default: // Air
                if (over) o = { "There's " + juce::String (s >= 2 ? "a lot of" : "a bit too much") + " fizz up top. It's brittle above 8 kHz.",
                                "The air range is " + a + " bright. Cymbals and S's will sound sizzly.",
                                "Too much top end sparkle. It's getting thin and glassy." };
                else o = { "It sounds dull. No sparkle or air compared to the reference.",
                           "The top end is " + a + " dark. It's missing some air.",
                           "It's " + juce::String (s >= 2 ? "dull and closed-in" : "a little dull") + " above 8 kHz." };
                break;
        }
        return pick (o, key);
    }

    juce::String allBalanced()
    {
        return pick ({ "Tonally you're really close to the reference. Nice.",
                       "Your tonal balance lines up with the reference. Good stuff.",
                       "Nothing stands out tonally. You're right in the zone." }, "balanced");
    }

    juce::String clash (const ClashInfo& c)
    {
        const auto key = c.nameA + "|" + c.nameB + c.rangeText;
        juce::StringArray o;
        const auto& A = c.nameA; const auto& B = c.nameB; const auto& r = c.rangeText;
        const bool kickBass = (c.kindA == Instrument::Kick && c.kindB == Instrument::Bass) || (c.kindA == Instrument::Bass && c.kindB == Instrument::Kick);

        if (kickBass)
        {
            const auto kick = c.kindA == Instrument::Kick ? A : B, bass = c.kindA == Instrument::Kick ? B : A;
            if (c.intermittent && c.sections.size() > 0)
                o = { "The " + kick + " and " + bass + " only clash in the " + joinNames (c.sections) + ". MaskMap will duck the " + bass + " only when the " + kick + " hits." };
            else
                o = { "The " + kick + " and " + bass + " are clashing. They're fighting over the same space around " + r + ", so neither one hits properly.",
                      "The " + kick + " and " + bass + " are fighting for the low end around " + r + ".",
                      "The " + bass + " is stepping on the " + kick + " around " + r + ". The punch gets lost." };
        }
        else if (isVocal (c.kindA) && isVocal (c.kindB))
            o = { "The " + A + " and " + B + " are stepping on each other around " + r + ".",
                  "The " + A + " and " + B + " are blurring together around " + r + ".",
                  "The " + B + " is crowding the " + A + " around " + r + "." };
        else if (isVocal (c.kindA))
            o = { "The " + A + " is getting buried by the " + B + ". It's sitting right on top of it around " + r + ".",
                  "The " + A + " is fighting the " + B + " around " + r + ", so it's not coming through.",
                  "The " + B + " is covering up the " + A + " around " + r + "." };
        else if (c.kindA == Instrument::Guitar && c.kindB == Instrument::Guitar)
            o = { "The " + A + " and " + B + " are blurring into one. They're both piled up around " + r + ".",
                  "The two guitars (" + A + " and " + B + ") are fighting each other around " + r + "." };
        else if (c.kindB == Instrument::Pad || c.kindA == Instrument::Pad)
        {
            const auto pad = c.kindB == Instrument::Pad ? B : A, other = c.kindB == Instrument::Pad ? A : B;
            o = { "The " + pad + " is filling up the " + r + " range and crowding out the " + other + ".",
                  "The " + pad + " is smothering the " + other + " around " + r + "." };
        }
        else if (isLowEnd (c.kindA) || isLowEnd (c.kindB))
            o = { "The " + A + " and " + B + " are fighting for the low end around " + r + ".",
                  "The " + B + " is muddying up the " + A + " around " + r + "." };
        else
            o = { A + " and " + B + " are clashing around " + r + ".",
                  A + " and " + B + " are covering each other up around " + r + ".",
                  "The " + B + " is masking the " + A + " around " + r + "." };

        auto text = pick (o, key);
        if (! kickBass && c.intermittent && c.sections.size() > 0)
            text << " It mostly happens in the " << joinNames (c.sections) << ".";
        else if (! kickBass && c.intermittent)
            text << " It only happens some of the time.";
        return text;
    }

    juce::String masked (const juce::String& p, const juce::StringArray& maskers, const juce::String& f)
    {
        return pick ({ "The " + p + " isn't cutting through. It's not that it's too quiet; the " + joinNames (maskers) + " " + (maskers.size() > 1 ? "are" : "is") + " covering it around " + f + ".",
                       "The " + p + " is getting lost, but turning it up won't fix it. The " + joinNames (maskers) + " " + (maskers.size() > 1 ? "are" : "is") + " sitting on top of it around " + f + "." }, "masked" + p);
    }

    juce::String tooQuiet (const juce::String& p, const juce::String& f)
    {
        return pick ({ "The " + p + " is a bit tucked away. Nothing's covering it around " + f + "; it's just quiet.",
                       "The " + p + " sits low in the mix. It's not being masked, it's simply on the quiet side." }, "quiet" + p);
    }

    juce::String culprits (const juce::StringArray& n)
    {
        if (n.isEmpty()) return {};
        return pick ({ "It's mostly the " + joinNames (n) + ".", "Main culprits: " + joinNames (n) + "." }, n.joinIntoString (","));
    }

    juce::String noSendsHint()
    {
        return "Put MaskMap in Send mode on your tracks to see which ones are causing problems.";
    }
}
