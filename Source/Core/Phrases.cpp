#include "Phrases.h"

namespace mm
{
namespace phrases
{
namespace
{
using Variants = std::vector<const char*>;

// [band][over?1:0][severity 0=slightly,1=clearly,2=way]
const Variants& balanceTable (int band, bool over, Severity sev)
{
    const int s = sev == Severity::Slightly ? 0 : (sev == Severity::Clearly ? 1 : 2);
    static const Variants table[kNumSummaryBands][2][3] = {
        // Sub
        { { { "The very bottom is a touch light. The sub doesn't quite reach down like the reference.",
              "There's a little less deep sub than the reference." },
            { "The sub is clearly lacking. You're missing that deep weight underneath.",
              "Not much happening down in the sub. The track feels lighter than the reference." },
            { "There's literally no low end. Where's the bass?",
              "The sub is basically missing. It'll sound thin on any decent system." } },
          { { "The sub is a little hotter than the reference.",
              "There's a bit more deep sub than the reference." },
            { "The sub is clearly too heavy. It's rumbling more than it should.",
              "Too much deep sub. It's eating headroom you could use elsewhere." },
            { "The song's way too low-heavy. The bottom end is swamping everything.",
              "It's way too low-heavy. The sub is drowning out the rest of the mix." } } },
        // Low
        { { { "The low end is a touch lighter than the reference.",
              "The bass could use a little more weight." },
            { "The low end is clearly thin. The bass isn't carrying the song.",
              "There's not enough bass. It sounds lean next to the reference." },
            { "There's literally no low end. Where's the bass?",
              "The low end is basically gone. It sounds thin and small." } },
          { { "The low end is a little heavier than the reference.",
              "Slightly bass-heavy compared to the reference." },
            { "It's clearly bass-heavy. The low end is starting to boom.",
              "Too much low end. It's getting boomy and a bit uncontrolled." },
            { "The song's way too low-heavy. The bottom end is swamping everything.",
              "Way too low-heavy compared to the reference. The bass is burying the rest of the mix." } } },
        // Low-mid
        { { { "The low-mids are a touch thin. It could use a bit more body.",
              "Slightly lacking warmth around 250-500 Hz." },
            { "It's clearly lacking body. Things feel thin around 250-500 Hz.",
              "Not much warmth. The 250-500 Hz range is noticeably light." },
            { "There's no body at all. It sounds thin and papery.",
              "The low-mids are gutted. Everything sounds hollow and weightless." } },
          { { "It's a touch muddy around 250-500 Hz.",
              "Slightly thick in the low-mids." },
            { "It's sounding muddy/boxy around 250-500 Hz.",
              "The low-mids are clearly clogged. It's getting muddy." },
            { "It's really muddy. The 250-500 Hz range is a swamp.",
              "Way too much low-mid. Everything sounds boxy and congested." } } },
        // Mid
        { { { "The mids are a little scooped compared to the reference.",
              "Slightly less midrange than the reference." },
            { "The mids feel scooped. Things sound hollow and far away.",
              "The midrange is clearly lacking. The main parts feel distant." },
            { "The mids are completely scooped. It sounds hollow and empty in the middle.",
              "There's a hole in the middle of the mix. The mids are way down." } },
          { { "The mids are a little forward.",
              "Slightly more midrange than the reference." },
            { "The mids are clearly too forward. It's getting honky.",
              "Too much midrange. Things sound a bit nasal and in your face." },
            { "Way too much midrange. It's honky and crowded.",
              "The mids are massively overcooked. It sounds like it's coming through a phone." } } },
        // High-mid
        { { { "The high-mids are a touch soft.",
              "Slightly less bite than the reference." },
            { "It's lacking bite. The high-mids are clearly down.",
              "Not enough edge. Things feel soft around 2-4 kHz." },
            { "There's no bite at all. It sounds blunt and muffled.",
              "The high-mids are way down. Nothing has any attack or edge." } },
          { { "It's a little edgy around 2-4 kHz.",
              "Slightly more bite than the reference." },
            { "It's getting harsh and fatiguing up top.",
              "The high-mids are clearly too hot. It's getting harsh." },
            { "It's really harsh. The 2-4 kHz range will wear people out fast.",
              "Way too much bite. It's harsh and painful to listen to loud." } } },
        // Presence
        { { { "Vocals and leads could cut through a little more.",
              "Slightly less presence than the reference." },
            { "Vocals and leads aren't cutting through.",
              "The presence range is clearly down. Lead parts feel tucked away." },
            { "There's no presence at all. Vocals and leads are stuck behind a curtain.",
              "The presence range is way down. Nothing is cutting through." } },
          { { "It's a little sharp around 4-8 kHz.",
              "Slightly more presence than the reference." },
            { "It's getting harsh and fatiguing up top.",
              "The presence range is clearly hot. Esses and cymbals are getting spitty." },
            { "It's piercing. 4-8 kHz is way too hot.",
              "Way too much presence. It's sharp and spitty." } } },
        // Air
        { { { "A touch less air than the reference.",
              "It could use a little more sparkle on top." },
            { "It sounds dull. No sparkle or air compared to the reference.",
              "The top end is clearly lacking. It sounds a bit closed-in." },
            { "It sounds really dull, like there's a blanket over the speakers.",
              "There's no air at all. The top end is completely missing." } },
          { { "A touch more air than the reference.",
              "Slightly bright on the very top." },
            { "It's clearly too bright on top. It's getting fizzy.",
              "Too much air. The very top end is sizzling." },
            { "Way too bright. The top end is fizzy and brittle.",
              "The air band is massively overcooked. It sounds thin and brittle." } } },
    };
    return table[band][over ? 1 : 0][s];
}

const char* pickV (const Variants& v, int variant)
{
    return v[(size_t) (((variant % (int) v.size()) + (int) v.size()) % (int) v.size())];
}
} // namespace

juce::String fill (juce::String t, const std::map<juce::String, juce::String>& values)
{
    for (auto& [k, v] : values)
        t = t.replace ("{" + k + "}", v);
    return t;
}

juce::String capitaliseFirst (const juce::String& s)
{
    if (s.isEmpty())
        return s;
    return s.substring (0, 1).toUpperCase() + s.substring (1);
}

juce::String gainText (float g)
{
    auto r = std::round (std::abs (g) * 2.0f) / 2.0f;
    r = juce::jmax (0.5f, r);
    return (std::abs (r - std::round (r)) < 0.01f ? juce::String ((int) std::round (r)) : juce::String (r, 1)) + " dB";
}

juce::String gainRangeText (float g)
{
    const int lo = juce::jlimit (1, 5, (int) std::floor (std::abs (g)));
    return juce::String (lo) + juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x93")) + juce::String (lo + 1) + " dB";
}

static juce::String pluralise (juce::String w)
{
    w = w.toLowerCase();
    if (w.endsWith ("s") || w.endsWith ("x") || w.endsWith ("ch") || w.endsWith ("sh"))
        return w + "es";
    return w + "s";
}

juce::String sectionsText (const juce::StringArray& names)
{
    if (names.isEmpty())
        return {};
    // "Chorus 1", "Chorus 2" -> "choruses"
    juce::StringArray stems;
    for (auto& n : names)
        stems.addIfNotAlreadyThere (n.trimCharactersAtEnd ("0123456789 ").trim().toLowerCase());
    if (stems.size() == 1 && names.size() > 1)
        return pluralise (stems[0]);
    if (stems.size() == 1)
        return stems[0];
    juce::StringArray lower;
    for (auto& n : names)
        lower.add (n.toLowerCase());
    if (lower.size() == 2)
        return lower[0] + " and " + lower[1];
    auto last = lower[lower.size() - 1];
    lower.remove (lower.size() - 1);
    return lower.joinIntoString (", ") + " and " + last;
}

juce::String balanceHeadline (int band, bool over, Severity sev, int variant)
{
    if (sev == Severity::Balanced)
        return {};
    return pickV (balanceTable (band, over, sev), variant);
}

juce::String balancePracticalMixBus (int band, bool over, float diffDb, int variant)
{
    static const double centreHz[kNumSummaryBands] = { 45, 120, 300, 1000, 3000, 5500, 12000 };
    const auto f = formatFrequency (centreHz[band]);
    const auto amt = gainRangeText (juce::jmin (6.0f, std::abs (diffDb) * 0.7f));
    static const Variants overV = {
        "Try a wide cut of around {amt} at {f} on the mix bus, or find the track causing it in the MaskMap tab.",
        "A broad {amt} dip around {f} on the mix bus would get you close. Better still, find the culprit in the MaskMap tab.",
    };
    static const Variants underV = {
        "Try a gentle wide boost of around {amt} at {f} on the mix bus, or bring up the parts that live there.",
        "A broad {amt} lift around {f} on the mix bus would get you close, or turn up the instruments that carry that range.",
    };
    juce::String t = over ? pickV (overV, variant) : pickV (underV, variant);
    if (band == Sub && over) t = "Try a low shelf down {amt} below about 60 Hz on the mix bus, or high-pass the tracks that don't need sub.";
    if (band == Air && ! over) t = "Try a high shelf up {amt} above about 10 kHz on the mix bus, or brighten the vocal and cymbals.";
    return fill (t, { { "amt", amt }, { "f", f } });
}

juce::String balancedEverything (int variant)
{
    static const Variants v = { "Tonally you're really close to the reference. Nice.",
                                "That's a really close match to the reference. Good stuff.",
                                "Nothing major to fix tonally. You're right in the pocket with the reference." };
    return pickV (v, variant);
}

juce::String clashHeadline (ClashKind kind, int variant)
{
    static const Variants kickBass = {
        "The {A} and {B} are clashing. They're fighting over the same space around {range}, so neither one hits properly.",
        "The {A} and {B} are clashing around {range}. They're stepping on each other and the low end is getting smeared.",
        "The {A} and {B} are clashing, fighting for the low end around {range}. Neither one is punching through.",
    };
    static const Variants lowEnd = {
        "The {A} and {B} are fighting for the low end around {range}.",
        "The {A} is crowding the {B} down around {range}. The bottom end is getting cluttered.",
        "The {A} and {B} are both piling up around {range}, so the low end is getting muddy.",
    };
    static const Variants vocal = {
        "The vocals are getting buried by the {B}. The {B} is sitting right on top of them around {range}.",
        "The {A} is getting buried by the {B} around {range}. They're fighting for the same space.",
        "The {A} is getting buried by the {B} around {range}, so the words are getting lost.",
    };
    static const Variants vocalVocal = {
        "The {A} and {B} are stepping on each other around {range}.",
        "The {A} and {B} are blurring together around {range}, so neither vocal stands out.",
    };
    static const Variants same = {
        "The {A} and {B} are blurring into one. They're both piled up around {range}.",
        "The {A} and {B} are sitting in exactly the same spot around {range}, so they're merging into one sound.",
    };
    static const Variants pad = {
        "The {A} is filling up the whole {range} range and crowding out the other tracks.",
        "The {A} is hogging {range} and crowding out {B}.",
    };
    static const Variants generic = {
        "The {A} and {B} are fighting over {range}.",
        "The {A} is masking the {B} around {range}.",
        "The {A} and {B} are crowding each other around {range}.",
    };
    static const Variants neutral = {
        "{A} and {B} are clashing around {range}.",
        "{A} and {B} are overlapping a lot around {range}.",
    };
    switch (kind)
    {
        case ClashKind::KickBass: return pickV (kickBass, variant);
        case ClashKind::LowEnd: return pickV (lowEnd, variant);
        case ClashKind::VocalBuried: return pickV (vocal, variant);
        case ClashKind::VocalVocal: return pickV (vocalVocal, variant);
        case ClashKind::SameKind: return pickV (same, variant);
        case ClashKind::PadEverything: return pickV (pad, variant);
        case ClashKind::Generic: return pickV (generic, variant);
        case ClashKind::Neutral: return pickV (neutral, variant);
    }
    return pickV (generic, variant);
}

juce::String intermittentHeadline (bool haveSections, int variant)
{
    static const Variants withSections = {
        "The {A} and {B} only clash in the {sections}. A dynamic EQ would fix it without touching the rest of the song.",
        "The {A} and {B} only get in each other's way in the {sections}, around {range}. A dynamic EQ is the cleanest fix.",
    };
    static const Variants without = {
        "The {A} and {B} only clash some of the time (about {pct}% of the time they play), around {range}. A dynamic EQ would fix it without touching the rest.",
        "Every now and then the {A} and {B} collide around {range} (about {pct}% of the time). A dynamic EQ would sort it out.",
    };
    return pickV (haveSections ? withSections : without, variant);
}

juce::String maskedHeadline (int variant)
{
    static const Variants v = {
        "{A} isn't cutting through. It's not that it's too quiet; the {B} is covering it around {range}.",
        "The {A} is getting lost around {range}, and it's not a level problem. The {B} is sitting on top of it.",
    };
    return pickV (v, variant);
}

juce::String noSendsHint()
{
    return "Put MaskMap in Send mode on your tracks to see which ones are causing problems.";
}
} // namespace phrases

void PhraseRotator::beginPass()
{
    current.clear();
}

void PhraseRotator::endPass()
{
    previous = current;
}

int PhraseRotator::pick (const juce::String& key)
{
    if (! current.contains (key))
    {
        current.add (key);
        if (! previous.contains (key))
            appearances[key] += 1;
    }
    return (int) ((juce::uint32) key.hashCode() % 7u) + appearances[key];
}
} // namespace mm
