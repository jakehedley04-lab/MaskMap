#include "Bands.h"

namespace mm
{
const std::array<double, kNumBands>& bandCentres()
{
    static const std::array<double, kNumBands> c { 20, 25, 31.5, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500, 630,
                                                  800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000,
                                                  12500, 16000, 20000 };
    return c;
}

double bandLowerEdge (int b) { return bandCentres()[(size_t) b] * std::pow (2.0, -1.0 / 6.0); }
double bandUpperEdge (int b) { return bandCentres()[(size_t) b] * std::pow (2.0, 1.0 / 6.0); }

int bandForFrequency (double hz)
{
    int best = 0;
    double bestDist = 1e9;
    for (int b = 0; b < kNumBands; ++b)
    {
        auto d = std::abs (std::log2 (juce::jmax (1.0, hz) / bandCentres()[(size_t) b]));
        if (d < bestDist) { bestDist = d; best = b; }
    }
    return best;
}

const std::array<SummaryBandInfo, kNumSummaryBands>& summaryBands()
{
    static const std::array<SummaryBandInfo, kNumSummaryBands> s { {
        { "Sub", 20, 60, 0, 4 },
        { "Low", 60, 250, 5, 10 },
        { "Low-mid", 250, 500, 11, 13 },
        { "Mid", 500, 2000, 14, 19 },
        { "High-mid", 2000, 4000, 20, 22 },
        { "Presence", 4000, 8000, 23, 25 },
        { "Air", 8000, 20000, 26, 30 },
    } };
    return s;
}

int summaryBandForBand (int band)
{
    for (int s = 0; s < kNumSummaryBands; ++s)
        if (band >= summaryBands()[(size_t) s].firstBand && band <= summaryBands()[(size_t) s].lastBand)
            return s;
    return kNumSummaryBands - 1;
}

SummaryArray summarise (const BandArray& db)
{
    SummaryArray out {};
    for (int s = 0; s < kNumSummaryBands; ++s)
    {
        const auto& info = summaryBands()[(size_t) s];
        double sum = 0;
        for (int b = info.firstBand; b <= info.lastBand; ++b)
            sum += dbToPower (db[(size_t) b]);
        out[(size_t) s] = powerToDb (sum / (info.lastBand - info.firstBand + 1));
    }
    return out;
}

float earWeight (int band)
{
    // Softened A-weighting: keeps the low end relevant while favouring 1-5 kHz.
    const double f = bandCentres()[(size_t) band];
    const double f2 = f * f;
    const double ra = (12194.0 * 12194.0 * f2 * f2)
                      / ((f2 + 20.6 * 20.6) * std::sqrt ((f2 + 107.7 * 107.7) * (f2 + 737.9 * 737.9)) * (f2 + 12194.0 * 12194.0));
    const double aDb = 20.0 * std::log10 (ra) + 2.0;
    return (float) juce::jlimit (0.0, 1.0, 0.35 + 0.65 * std::pow (10.0, aDb / 40.0));
}

float earWeightForSummary (int s)
{
    const auto& info = summaryBands()[(size_t) s];
    float sum = 0;
    for (int b = info.firstBand; b <= info.lastBand; ++b)
        sum += earWeight (b);
    return sum / (float) (info.lastBand - info.firstBand + 1);
}

juce::String formatFrequency (double hz)
{
    if (hz >= 1000.0)
    {
        auto k = hz / 1000.0;
        auto rounded = std::round (k * 10.0) / 10.0;
        if (std::abs (rounded - std::round (rounded)) < 0.05)
            return juce::String ((int) std::round (rounded)) + " kHz";
        return juce::String (rounded, 1) + " kHz";
    }
    if (hz >= 100.0)
        return juce::String ((int) (std::round (hz / 10.0) * 10.0)) + " Hz";
    return juce::String ((int) std::round (hz)) + " Hz";
}

double niceFrequency (double hz)
{
    static const double nice[] = { 20, 25, 30, 40, 50, 60, 70, 80, 90, 100, 120, 150, 180, 200, 250, 300, 350, 400, 500,
                                   600, 700, 800, 900, 1000, 1200, 1500, 2000, 2500, 3000, 3500, 4000, 5000, 6000, 7000,
                                   8000, 10000, 12000, 14000, 16000, 18000, 20000 };
    double best = nice[0];
    for (auto n : nice)
        if (std::abs (std::log (n / hz)) < std::abs (std::log (best / hz)))
            best = n;
    return best;
}

juce::String formatRange (double lo, double hi)
{
    lo = niceFrequency (lo);
    hi = niceFrequency (hi);
    if (hi <= lo)
        return formatFrequency (lo);
    if (lo >= 1000.0 && hi >= 1000.0)
    {
        auto loS = formatFrequency (lo).upToFirstOccurrenceOf (" ", false, false);
        return loS + juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x93")) + formatFrequency (hi);
    }
    if (lo < 1000.0 && hi < 1000.0)
        return juce::String ((int) lo) + juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x93")) + formatFrequency (hi);
    return formatFrequency (lo) + juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x93")) + formatFrequency (hi);
}

juce::String formatBandRange (int bandLo, int bandHi)
{
    if (bandLo == bandHi)
        return formatFrequency (bandCentres()[(size_t) bandLo]);
    return formatRange (bandLowerEdge (bandLo), bandUpperEdge (bandHi));
}

BinWeights makeBinWeights (double sampleRate, int fftSize)
{
    BinWeights w;
    w.perBand.resize (kNumBands);
    const double binHz = sampleRate / fftSize;
    const int numBins = fftSize / 2;
    for (int b = 0; b < kNumBands; ++b)
    {
        const double lo = bandLowerEdge (b), hi = juce::jmin (bandUpperEdge (b), sampleRate * 0.5);
        if (hi <= lo)
            continue;
        const int kLo = juce::jmax (0, (int) std::floor (lo / binHz - 0.5));
        const int kHi = juce::jmin (numBins, (int) std::ceil (hi / binHz + 0.5));
        for (int k = kLo; k <= kHi; ++k)
        {
            const double binLo = (k - 0.5) * binHz, binHi = (k + 0.5) * binHz;
            const double overlap = juce::jmin (hi, binHi) - juce::jmax (lo, binLo);
            if (overlap > 0)
                w.perBand[(size_t) b].push_back ({ k, (float) (overlap / binHz) });
        }
    }
    return w;
}
} // namespace mm
