#pragma once

#include <array>
#include <vector>
#include <utility>
#include <cmath>
#include <juce_core/juce_core.h>

namespace mm
{
constexpr int kNumBands = 31;        // 1/3-octave bands, 20 Hz .. 20 kHz
constexpr int kNumSummaryBands = 7;  // Sub, Low, Low-mid, Mid, High-mid, Presence, Air
constexpr float kSilenceDb = -150.0f;

using BandArray = std::array<float, kNumBands>;
using SummaryArray = std::array<float, kNumSummaryBands>;

/** ISO 1/3-octave centre frequencies from 20 Hz to 20 kHz. */
const std::array<double, kNumBands>& bandCentres();
double bandLowerEdge (int band);
double bandUpperEdge (int band);
int bandForFrequency (double hz);  // nearest band

enum SummaryBand { Sub = 0, Low, LowMid, Mid, HighMid, Presence, Air };

struct SummaryBandInfo
{
    const char* name;
    double lo, hi;
    int firstBand, lastBand;  // inclusive range of 1/3-octave bands
};

const std::array<SummaryBandInfo, kNumSummaryBands>& summaryBands();
int summaryBandForBand (int band);

/** Power-average (in the linear domain) the 1/3-octave dB values of each summary band. */
SummaryArray summarise (const BandArray& db);

/** How sensitive the ear is in this band (0..1, peaks around 2-5 kHz). */
float earWeight (int band);
float earWeightForSummary (int summaryBand);

inline float powerToDb (double p) { return p > 1.0e-15 ? (float) (10.0 * std::log10 (p)) : kSilenceDb; }
inline double dbToPower (float db) { return std::pow (10.0, db / 10.0); }

/** Plain-English frequency formatting: "300 Hz", "2.5 kHz". */
juce::String formatFrequency (double hz);
/** Rounds band edges to friendly numbers: "60-90 Hz", "1-3 kHz". */
juce::String formatRange (double lo, double hi);
juce::String formatBandRange (int bandLo, int bandHi);
double niceFrequency (double hz);

/** Fractional FFT-bin weights for each 1/3-octave band (handles bands narrower than a bin). */
struct BinWeights
{
    std::vector<std::vector<std::pair<int, float>>> perBand;
};
BinWeights makeBinWeights (double sampleRate, int fftSize);
} // namespace mm
