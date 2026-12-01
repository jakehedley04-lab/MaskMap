#include "FixTypes.h"
#include "Dsp.h"

namespace maskmap
{
    static BiquadCoeffs coeffsFor (const FixBand& b, float gain, double sr)
    {
        switch (b.getType())
        {
            case FixType::LowShelf:  return design::lowShelf (sr, b.freq, 0.707, gain);
            case FixType::HighShelf: return design::highShelf (sr, b.freq, 0.707, gain);
            case FixType::LowCut:    return design::highPass (sr, b.freq, 0.707);
            case FixType::Bell:
            case FixType::DynamicBell:
            default:                 return design::peak (sr, b.freq, b.q, gain);
        }
    }

    float FixSettings::responseDb (float f, float dyn, bool includeLevel) const
    {
        double total = includeLevel ? (double) volumeDb + makeupDb : 0.0;
        for (int i = 0; i < numBands; ++i)
        {
            const auto& b = bands[i];
            if (! b.isActive()) continue;
            const float g = b.isDynamic() ? b.gainDb * dyn : b.gainDb;
            if (! b.isLowCut() && std::abs (g) < 0.001f) continue;
            total += coeffsFor (b, g, 48000.0).magnitudeDb (std::min (f, 20000.0f), 48000.0);
        }
        return (float) total;
    }

    BandArray FixSettings::responseAtBands (float dyn, bool includeLevel) const
    {
        BandArray r {};
        for (int b = 0; b < kNumBands; ++b)
            r[(size_t) b] = responseDb (bandCentres()[(size_t) b], dyn, includeLevel);
        return r;
    }

    juce::String fixTypeName (FixType t)
    {
        switch (t)
        {
            case FixType::LowShelf:    return "low shelf";
            case FixType::HighShelf:   return "high shelf";
            case FixType::LowCut:      return "low cut";
            case FixType::DynamicBell: return "dynamic";
            case FixType::Bell:
            default:                   return "bell";
        }
    }

    static juce::String dbText (float db)
    {
        return (db > 0 ? "+" : juce::String (juce::CharPointer_UTF8 ("\xe2\x88\x92"))) + juce::String (std::abs (db), 1) + " dB";
    }

    juce::StringArray FixSettings::describe (const std::function<juce::String (const juce::String&)>& nameFor) const
    {
        juce::StringArray lines;
        for (int i = 0; i < numBands; ++i)
        {
            const auto& b = bands[i];
            if (! b.isActive()) continue;
            const auto f = frequencyText (b.freq);
            switch (b.getType())
            {
                case FixType::LowCut:    lines.add ("Low cut below " + f); break;
                case FixType::LowShelf:  lines.add (dbText (b.gainDb) + " below " + f + ", low shelf"); break;
                case FixType::HighShelf: lines.add (dbText (b.gainDb) + " above " + f + ", high shelf"); break;
                case FixType::DynamicBell:
                {
                    auto who = nameFor ? nameFor (b.getTrigger()) : juce::String();
                    lines.add ("Ducks up to " + dbText (b.gainDb) + " at " + f + (who.isNotEmpty() ? " when " + who + " plays" : juce::String()));
                    break;
                }
                case FixType::Bell:
                default:
                    lines.add (dbText (b.gainDb) + " at " + f + (b.q < 1.0f ? ", wide " : ", narrow ") + (b.gainDb < 0 ? "cut" : "boost"));
                    break;
            }
        }
        if (std::abs (volumeDb) > 0.001f) lines.add ("Volume " + dbText (volumeDb));
        if (std::abs (makeupDb) > 0.001f) lines.add ("Level top-up " + dbText (makeupDb));
        return lines;
    }

    juce::ValueTree FixSettings::toValueTree() const
    {
        juce::ValueTree t ("Fixes");
        t.setProperty ("volumeDb", volumeDb, nullptr);
        t.setProperty ("makeupDb", makeupDb, nullptr);
        for (int i = 0; i < numBands; ++i)
        {
            const auto& b = bands[i];
            juce::ValueTree bt ("Band");
            bt.setProperty ("type", b.type, nullptr);
            bt.setProperty ("freq", b.freq, nullptr);
            bt.setProperty ("gain", b.gainDb, nullptr);
            bt.setProperty ("q", b.q, nullptr);
            bt.setProperty ("key", b.getKey(), nullptr);
            bt.setProperty ("trigger", b.getTrigger(), nullptr);
            bt.setProperty ("triggerFreq", b.triggerFreq, nullptr);
            bt.setProperty ("threshold", b.thresholdDb, nullptr);
            t.appendChild (bt, nullptr);
        }
        return t;
    }

    FixSettings FixSettings::fromValueTree (const juce::ValueTree& t)
    {
        FixSettings s;
        if (! t.isValid()) return s;
        s.volumeDb = juce::jlimit (-24.0f, 12.0f, (float) t.getProperty ("volumeDb", 0.0f));
        s.makeupDb = juce::jlimit (-12.0f, 12.0f, (float) t.getProperty ("makeupDb", 0.0f));
        for (int i = 0; i < t.getNumChildren() && s.numBands < kMaxFixBands; ++i)
        {
            auto bt = t.getChild (i);
            auto& b = s.bands[s.numBands++];
            b.type = juce::jlimit (0, 4, (int) bt.getProperty ("type", 0));
            b.freq = juce::jlimit (10.0f, 22000.0f, (float) bt.getProperty ("freq", 1000.0f));
            b.gainDb = juce::jlimit (-24.0f, 12.0f, (float) bt.getProperty ("gain", 0.0f));
            b.q = juce::jlimit (0.1f, 10.0f, (float) bt.getProperty ("q", 1.0f));
            b.setKey (bt.getProperty ("key").toString());
            b.setTrigger (bt.getProperty ("trigger").toString());
            b.triggerFreq = (float) bt.getProperty ("triggerFreq", 0.0f);
            b.thresholdDb = (float) bt.getProperty ("threshold", -40.0f);
        }
        return s;
    }
}
