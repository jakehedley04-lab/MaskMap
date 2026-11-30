#include "EqTypes.h"
#include "../Core/Bands.h"

namespace mm
{
const juce::StringArray& bandTypeNames()
{
    static const juce::StringArray names { "Bell", "Low shelf", "High shelf", "Low cut", "High cut", "Dynamic bell" };
    return names;
}

bool EqBand::approxEquals (const EqBand& o) const
{
    if (on != o.on)
        return false;
    if (! on)
        return true;
    return type == o.type && std::abs (freq - o.freq) < 0.5f + freq * 0.002f && std::abs (gain - o.gain) < 0.05f
           && std::abs (q - o.q) < 0.01f + q * 0.01f
           && (type != BandType::DynamicBell || (std::abs (threshold - o.threshold) < 0.1f && triggerId == o.triggerId));
}

bool EqSettings::isFlat() const
{
    for (auto& b : bands)
        if (b.isActive())
            return false;
    return true;
}

int EqSettings::numActive() const
{
    int n = 0;
    for (auto& b : bands)
        n += b.isActive() ? 1 : 0;
    return n;
}

bool EqSettings::approxEquals (const EqSettings& o) const
{
    for (int i = 0; i < kNumEqBands; ++i)
        if (! bands[(size_t) i].approxEquals (o.bands[(size_t) i]))
            return false;
    return true;
}

juce::ValueTree EqSettings::toValueTree (const juce::Identifier& type) const
{
    juce::ValueTree t (type);
    for (int i = 0; i < kNumEqBands; ++i)
    {
        const auto& b = bands[(size_t) i];
        juce::ValueTree bt ("Band");
        bt.setProperty ("index", i, nullptr);
        bt.setProperty ("on", b.on, nullptr);
        bt.setProperty ("type", (int) b.type, nullptr);
        bt.setProperty ("freq", b.freq, nullptr);
        bt.setProperty ("gain", b.gain, nullptr);
        bt.setProperty ("q", b.q, nullptr);
        bt.setProperty ("threshold", b.threshold, nullptr);
        bt.setProperty ("recommended", b.recommended, nullptr);
        bt.setProperty ("triggerId", b.triggerId, nullptr);
        bt.setProperty ("triggerName", b.triggerName, nullptr);
        t.appendChild (bt, nullptr);
    }
    return t;
}

EqSettings EqSettings::fromValueTree (const juce::ValueTree& t)
{
    EqSettings s;
    for (auto bt : t)
    {
        const int i = bt.getProperty ("index", -1);
        if (i < 0 || i >= kNumEqBands)
            continue;
        auto& b = s.bands[(size_t) i];
        b.on = bt.getProperty ("on", false);
        b.type = (BandType) juce::jlimit (0, 5, (int) bt.getProperty ("type", 0));
        b.freq = bt.getProperty ("freq", 1000.0f);
        b.gain = bt.getProperty ("gain", 0.0f);
        b.q = bt.getProperty ("q", 0.9f);
        b.threshold = bt.getProperty ("threshold", -30.0f);
        b.recommended = bt.getProperty ("recommended", false);
        b.triggerId = bt.getProperty ("triggerId", "").toString();
        b.triggerName = bt.getProperty ("triggerName", "").toString();
    }
    return s;
}

static juce::String gainWords (float g)
{
    auto a = std::abs (g);
    auto r = std::round (a * 2.0f) / 2.0f;
    return (std::abs (r - std::round (r)) < 0.01f ? juce::String ((int) std::round (r)) : juce::String (r, 1)) + " dB";
}

static const char* widthWord (float q)
{
    if (q < 0.8f) return "wide";
    if (q < 2.0f) return "medium";
    return "narrow";
}

juce::String describeBand (const EqBand& b)
{
    const auto f = formatFrequency (b.freq);
    switch (b.type)
    {
        case BandType::LowCut: return "Low cut at " + f;
        case BandType::HighCut: return "High cut at " + f;
        case BandType::LowShelf: return juce::String (b.gain < 0 ? "Low shelf down " : "Low shelf up ") + gainWords (b.gain) + " below " + f;
        case BandType::HighShelf: return juce::String (b.gain < 0 ? "High shelf down " : "High shelf up ") + gainWords (b.gain) + " above " + f;
        case BandType::DynamicBell:
        {
            juce::String s = juce::String (b.gain < 0 ? "Dynamic cut of up to " : "Dynamic boost of up to ") + gainWords (b.gain) + " at " + f;
            if (b.triggerId.isNotEmpty())
                s << " when " << (b.triggerName.isNotEmpty() ? b.triggerName : juce::String ("the trigger track")) << " hits";
            return s;
        }
        case BandType::Bell:
        default:
            return juce::String (b.gain < 0 ? "Cut " : "Boost ") + gainWords (b.gain) + " at " + f + " (" + widthWord (b.q) + ")";
    }
}

juce::String EqSettings::describe() const
{
    juce::StringArray parts;
    for (auto& b : bands)
        if (b.isActive())
            parts.add (describeBand (b));
    if (parts.isEmpty())
        return "Flat (no changes)";
    auto s = parts.joinIntoString (", ");
    // lower-case everything after the first move
    for (int i = 1; i < parts.size(); ++i)
        parts.set (i, parts[i].substring (0, 1).toLowerCase() + parts[i].substring (1));
    return parts.joinIntoString (", ");
}
} // namespace mm
