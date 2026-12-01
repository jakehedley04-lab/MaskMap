#pragma once

#include <array>
#include <vector>
#include <utility>
#include <mutex>
#include <map>
#include <memory>
#include <juce_dsp/juce_dsp.h>

// 1/3-octave bands (31, 20 Hz - 20 kHz) and the 7 summary bands.
namespace maskmap
{
    constexpr int kNumBands   = 31;
    constexpr int kNumSummary = 7;

    using BandArray    = std::array<float, kNumBands>;
    using SummaryArray = std::array<float, kNumSummary>;

    enum Summary { Sub = 0, Low, LowMid, Mid, HighMid, Presence, Air };

    const std::array<float, kNumBands>& bandCentres();
    int  summaryOfBand (int band);
    std::pair<int, int> summaryBandRange (int summary);   // first, last (inclusive)
    const char* summaryName (int summary);                 // "Low-mid"
    const char* summaryRangeText (int summary);            // "250-500 Hz"
    float summaryEarWeight (int summary);
    float bandEarWeight (int band);
    float bandKWeightPower (int band);                     // K-weighting power gain at band centre
    juce::String frequencyText (float hz);                 // "300 Hz", "2.5 kHz"
    juce::String bandRangeText (int firstBand, int lastBand);

    inline float bandLowEdge (int b)  { return bandCentres()[(size_t) b] / std::pow (2.0f, 1.0f / 6.0f); }
    inline float bandHighEdge (int b) { return bandCentres()[(size_t) b] * std::pow (2.0f, 1.0f / 6.0f); }

    /** Band index closest to a frequency. */
    int bandForFrequency (float hz);

    //==========================================================================
    /** Precomputed "which FFT bins belong to which band" table, built once per
        FFT size and sample rate and shared by every instance. */
    struct BinTable
    {
        struct Entry { int first = 0, last = -1; float weight = 1.0f; };
        std::array<Entry, kNumBands> entries {};

        static std::shared_ptr<const BinTable> get (int fftSize, double sampleRate);
    };

    /** One shared FFT + Hann window per size, created once and reused. */
    class SpectrumTools
    {
    public:
        static const SpectrumTools& get (int order); // order 11 = 2048, 12 = 4096

        int size() const noexcept { return fftSize; }

        /** Turns 'size()' time samples into 31 band powers (mean-square units,
            independent of FFT size and sample rate). 'scratch' must hold
            2 * size() floats. */
        void bandPowers (const float* samples, double sampleRate, double* outPowers, float* scratch) const;

    private:
        explicit SpectrumTools (int order);
        int fftSize;
        std::unique_ptr<juce::dsp::FFT> fft;
        std::vector<float> window;
        double norm = 1.0;
    };

    //==========================================================================
    /** Converts band powers to normalised dB curves and summary bands. */
    struct Curve
    {
        BandArray    bandDb {};    // normalised: 0 dB = whole-curve K-weighted loudness
        SummaryArray summaryDb {};
        bool valid = false;

        static Curve fromPowers (const std::array<double, kNumBands>& powers);
    };

    double kWeightedSum (const std::array<double, kNumBands>& powers);

    /** Mix-vs-reference difference. Both curves are already loudness-
        normalised; they are then lined up where most of the spectrum agrees
        (median offset), so one heavy band doesn't make every other band look
        too quiet. */
    struct Comparison
    {
        BandArray band {};
        SummaryArray summary {};
        float offset = 0;
    };
    Comparison compareCurves (const Curve& mix, const Curve& ref);
}
