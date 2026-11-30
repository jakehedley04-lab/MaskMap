#include "Parameters.h"
#include "../Core/Bands.h"

namespace mm::params
{
juce::String bandId (int band, const char* what) { return "b" + juce::String (band + 1) + "_" + what; }

static const float defaultFreqs[kNumEqBands] = { 60, 150, 400, 1000, 2500, 5000, 10000, 16000 };

juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    auto freqRange = NormalisableRange<float> (20.0f, 20000.0f,
        [] (float s, float e, float v) { return s * std::pow (e / s, v); },
        [] (float s, float e, float v) { return std::log (v / s) / std::log (e / s); },
        [] (float s, float e, float v) { return jlimit (s, e, v); });
    auto qRange = NormalisableRange<float> (0.1f, 10.0f,
        [] (float s, float e, float v) { return s * std::pow (e / s, v); },
        [] (float s, float e, float v) { return std::log (v / s) / std::log (e / s); },
        [] (float s, float e, float v) { return jlimit (s, e, v); });

    auto freqText = [] (float v, int) { return formatFrequency (v); };
    auto dbText = [] (float v, int) { return String (v, 1) + " dB"; };
    auto qText = [] (float v, int) { return String (v, 2); };

    for (int b = 0; b < kNumEqBands; ++b)
    {
        const auto prefix = "Band " + String (b + 1) + " ";
        auto group = std::make_unique<AudioProcessorParameterGroup> ("band" + String (b + 1), prefix.trim(), "|");
        group->addChild (std::make_unique<AudioParameterBool> (ParameterID { bandId (b, "on"), 1 }, prefix + "On", false));
        group->addChild (std::make_unique<AudioParameterChoice> (ParameterID { bandId (b, "type"), 1 }, prefix + "Type", bandTypeNames(), 0));
        group->addChild (std::make_unique<AudioParameterFloat> (ParameterID { bandId (b, "freq"), 1 }, prefix + "Frequency", freqRange,
                                                                defaultFreqs[b], AudioParameterFloatAttributes().withLabel ("Hz").withStringFromValueFunction (freqText)));
        group->addChild (std::make_unique<AudioParameterFloat> (ParameterID { bandId (b, "gain"), 1 }, prefix + "Gain",
                                                                NormalisableRange<float> (-18.0f, 18.0f, 0.01f), 0.0f,
                                                                AudioParameterFloatAttributes().withLabel ("dB").withStringFromValueFunction (dbText)));
        group->addChild (std::make_unique<AudioParameterFloat> (ParameterID { bandId (b, "q"), 1 }, prefix + "Width (Q)", qRange, 0.9f,
                                                                AudioParameterFloatAttributes().withStringFromValueFunction (qText)));
        group->addChild (std::make_unique<AudioParameterFloat> (ParameterID { bandId (b, "thresh"), 1 }, prefix + "Dynamic threshold",
                                                                NormalisableRange<float> (-60.0f, 0.0f, 0.1f), -30.0f,
                                                                AudioParameterFloatAttributes().withLabel ("dB").withStringFromValueFunction (dbText)));
        layout.add (std::move (group));
    }
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { passthroughId, 1 }, "Pass-through", false));
    return layout;
}

void RawParams::attach (juce::AudioProcessorValueTreeState& s)
{
    for (int b = 0; b < kNumEqBands; ++b)
    {
        auto& rb = bands[(size_t) b];
        rb.on = s.getRawParameterValue (bandId (b, "on"));
        rb.type = s.getRawParameterValue (bandId (b, "type"));
        rb.freq = s.getRawParameterValue (bandId (b, "freq"));
        rb.gain = s.getRawParameterValue (bandId (b, "gain"));
        rb.q = s.getRawParameterValue (bandId (b, "q"));
        rb.thresh = s.getRawParameterValue (bandId (b, "thresh"));
    }
    passthrough = s.getRawParameterValue (passthroughId);
}

void RawParams::read (EqSettings& out) const noexcept
{
    for (int b = 0; b < kNumEqBands; ++b)
    {
        const auto& rb = bands[(size_t) b];
        auto& eb = out.bands[(size_t) b];
        eb.on = rb.on->load (std::memory_order_relaxed) > 0.5f;
        eb.type = (BandType) juce::jlimit (0, 5, (int) std::lround (rb.type->load (std::memory_order_relaxed)));
        eb.freq = rb.freq->load (std::memory_order_relaxed);
        eb.gain = rb.gain->load (std::memory_order_relaxed);
        eb.q = rb.q->load (std::memory_order_relaxed);
        eb.threshold = rb.thresh->load (std::memory_order_relaxed);
    }
}

void RawParams::snapshotValues (std::array<float, kNumEqBands * 6 + 1>& d) const noexcept
{
    size_t k = 0;
    for (auto& rb : bands)
    {
        d[k++] = rb.on->load (std::memory_order_relaxed);
        d[k++] = rb.type->load (std::memory_order_relaxed);
        d[k++] = rb.freq->load (std::memory_order_relaxed);
        d[k++] = rb.gain->load (std::memory_order_relaxed);
        d[k++] = rb.q->load (std::memory_order_relaxed);
        d[k++] = rb.thresh->load (std::memory_order_relaxed);
    }
    d[k] = passthrough->load (std::memory_order_relaxed);
}

static void setParam (juce::AudioProcessorValueTreeState& s, const juce::String& id, float value)
{
    if (auto* p = s.getParameter (id))
    {
        const float norm = p->convertTo0to1 (value);
        if (std::abs (p->getValue() - norm) > 1.0e-6f)
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost (norm);
            p->endChangeGesture();
        }
    }
}

void writeBandToParameters (juce::AudioProcessorValueTreeState& s, int b, const EqBand& band)
{
    setParam (s, bandId (b, "type"), (float) (int) band.type);
    setParam (s, bandId (b, "freq"), band.freq);
    setParam (s, bandId (b, "gain"), band.gain);
    setParam (s, bandId (b, "q"), band.q);
    setParam (s, bandId (b, "thresh"), band.threshold);
    setParam (s, bandId (b, "on"), band.on ? 1.0f : 0.0f);
}

void writeToParameters (juce::AudioProcessorValueTreeState& s, const EqSettings& eq)
{
    for (int b = 0; b < kNumEqBands; ++b)
        writeBandToParameters (s, b, eq.bands[(size_t) b]);
}

void setPassthroughParameter (juce::AudioProcessorValueTreeState& s, bool on)
{
    setParam (s, passthroughId, on ? 1.0f : 0.0f);
}
} // namespace mm::params
