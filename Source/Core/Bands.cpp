#include "Bands.h"
#include "Dsp.h"

namespace maskmap
{
    const std::array<float, kNumBands>& bandCentres()
    {
        static const std::array<float, kNumBands> c { 20.f, 25.f, 31.5f, 40.f, 50.f, 63.f, 80.f, 100.f, 125.f, 160.f,
                                                      200.f, 250.f, 315.f, 400.f, 500.f, 630.f, 800.f, 1000.f, 1250.f, 1600.f,
                                                      2000.f, 2500.f, 3150.f, 4000.f, 5000.f, 6300.f, 8000.f, 10000.f, 12500.f, 16000.f, 20000.f };
        return c;
    }

    static const std::array<std::pair<int, int>, kNumSummary> kSummaryRanges {{ { 0, 4 }, { 5, 10 }, { 11, 13 }, { 14, 19 }, { 20, 22 }, { 23, 25 }, { 26, 30 } }};

    int summaryOfBand (int band)
    {
        for (int s = 0; s < kNumSummary; ++s)
            if (band >= kSummaryRanges[(size_t) s].first && band <= kSummaryRanges[(size_t) s].second)
                return s;
        return kNumSummary - 1;
    }

    std::pair<int, int> summaryBandRange (int s) { return kSummaryRanges[(size_t) s]; }

    const char* summaryName (int s)
    {
        static const char* n[] = { "Sub", "Low", "Low-mid", "Mid", "High-mid", "Presence", "Air" };
        return n[s];
    }

    const char* summaryRangeText (int s)
    {
        static const char* n[] = { "20-60 Hz", "60-250 Hz", "250-500 Hz", "500 Hz-2 kHz", "2-4 kHz", "4-8 kHz", "8-20 kHz" };
        return n[s];
    }

    float summaryEarWeight (int s)
    {
        static const float w[] = { 0.5f, 0.8f, 0.9f, 1.0f, 1.2f, 1.0f, 0.7f };
        return w[s];
    }

    float bandEarWeight (int b)
    {
        const float f = bandCentres()[(size_t) b];
        if (f < 60)   return 0.4f;
        if (f < 250)  return 0.7f;
        if (f < 500)  return 0.85f;
        if (f < 2000) return 1.0f;
        if (f < 5000) return 1.2f;
        if (f < 8000) return 0.9f;
        return 0.6f;
    }

    float bandKWeightPower (int b)
    {
        static const std::array<float, kNumBands> table = []
        {
            std::array<float, kNumBands> t {};
            const auto pre = design::kPreFilter (48000.0), rlb = design::kRlbFilter (48000.0);
            for (int i = 0; i < kNumBands; ++i)
            {
                const double f = std::min (bandCentres()[(size_t) i], 20000.0f);
                t[(size_t) i] = (float) dbToPower (pre.magnitudeDb (f, 48000.0) + rlb.magnitudeDb (f, 48000.0));
            }
            return t;
        }();
        return table[(size_t) b];
    }

    juce::String frequencyText (float hz)
    {
        if (hz >= 1000.0f)
        {
            const float k = hz / 1000.0f;
            return (std::abs (k - std::round (k)) < 0.05f ? juce::String ((int) std::round (k)) : juce::String (k, 1)) + " kHz";
        }
        return juce::String ((int) std::round (hz / (hz >= 100 ? 10.0f : 1.0f)) * (hz >= 100 ? 10 : 1)) + " Hz";
    }

    juce::String bandRangeText (int a, int b)
    {
        if (a > b) std::swap (a, b);
        const float lo = a == b ? bandLowEdge (a) : bandCentres()[(size_t) a];
        const float hi = a == b ? bandHighEdge (b) : bandCentres()[(size_t) b];
        auto t = [] (float f)
        {
            if (f < 1000.0f) return juce::String ((int) std::round (f));
            auto k = juce::String (f / 1000.0f, f >= 10000 ? 0 : 1);
            if (k.endsWith (".0")) k = k.dropLastCharacters (2);
            return k;
        };
        if (hi >= 1000.0f && lo >= 1000.0f) return t (lo) + "-" + t (hi) + " kHz";
        if (hi >= 1000.0f)                  return t (lo) + " Hz-" + t (hi) + " kHz";
        return t (lo) + "-" + t (hi) + " Hz";
    }

    int bandForFrequency (float hz)
    {
        int best = 0; float bestD = 1e9f;
        for (int b = 0; b < kNumBands; ++b)
        {
            const float d = std::abs (std::log2 (std::max (hz, 1.0f) / bandCentres()[(size_t) b]));
            if (d < bestD) { bestD = d; best = b; }
        }
        return best;
    }

    //==========================================================================
    std::shared_ptr<const BinTable> BinTable::get (int fftSize, double sr)
    {
        static std::mutex lock;
        static std::map<std::pair<int, long long>, std::shared_ptr<const BinTable>> cache;
        const std::lock_guard<std::mutex> g (lock);

        const auto key = std::make_pair (fftSize, (long long) std::llround (sr));
        if (auto it = cache.find (key); it != cache.end())
            return it->second;

        auto t = std::make_shared<BinTable>();
        const double binHz = sr / fftSize;
        const int maxBin = fftSize / 2 - 1;

        for (int b = 0; b < kNumBands; ++b)
        {
            const double lo = bandLowEdge (b), hi = std::min ((double) bandHighEdge (b), sr * 0.5);
            auto& e = t->entries[(size_t) b];
            if (lo >= sr * 0.5) { e.first = 0; e.last = -1; continue; }

            int first = (int) std::ceil (lo / binHz), last = (int) std::ceil (hi / binHz) - 1;
            first = std::max (first, 1); last = std::min (last, maxBin);

            if (last >= first) { e.first = first; e.last = last; e.weight = 1.0f; }
            else
            {
                // Band narrower than one bin: use the nearest bin, scaled by
                // how much of that bin's width the band covers.
                const int nearest = std::clamp ((int) std::lround (bandCentres()[(size_t) b] / binHz), 1, maxBin);
                e.first = e.last = nearest;
                e.weight = (float) ((hi - lo) / binHz);
            }
        }

        cache[key] = t;
        return t;
    }

    //==========================================================================
    const SpectrumTools& SpectrumTools::get (int order)
    {
        static std::mutex lock;
        static std::map<int, std::unique_ptr<SpectrumTools>> tools;
        const std::lock_guard<std::mutex> g (lock);
        auto& t = tools[order];
        if (t == nullptr) t.reset (new SpectrumTools (order));
        return *t;
    }

    SpectrumTools::SpectrumTools (int order)
        : fftSize (1 << order), fft (std::make_unique<juce::dsp::FFT> (order)), window ((size_t) (1 << order))
    {
        double wp = 0;
        for (int i = 0; i < fftSize; ++i)
        {
            window[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * (float) kPi * (float) i / (float) fftSize);
            wp += (double) window[(size_t) i] * window[(size_t) i];
        }
        wp /= fftSize;
        // One-sided Parseval with window-power compensation:
        // mean square = 2 / (N^2 * wp) * sum |X_k|^2
        norm = 2.0 / ((double) fftSize * fftSize * wp);
    }

    void SpectrumTools::bandPowers (const float* samples, double sr, double* out, float* scratch) const
    {
        juce::FloatVectorOperations::multiply (scratch, samples, window.data(), fftSize);
        juce::FloatVectorOperations::clear (scratch + fftSize, fftSize);
        fft->performRealOnlyForwardTransform (scratch, true);

        const auto table = BinTable::get (fftSize, sr);
        for (int b = 0; b < kNumBands; ++b)
        {
            const auto& e = table->entries[(size_t) b];
            double sum = 0;
            for (int k = e.first; k <= e.last; ++k)
            {
                const double re = scratch[2 * k], im = scratch[2 * k + 1];
                sum += re * re + im * im;
            }
            out[b] = sum * e.weight * norm;
        }
    }

    //==========================================================================
    double kWeightedSum (const std::array<double, kNumBands>& p)
    {
        double s = 0;
        for (int b = 0; b < kNumBands; ++b) s += p[(size_t) b] * bandKWeightPower (b);
        return s;
    }

    Comparison compareCurves (const Curve& mix, const Curve& ref)
    {
        Comparison c;
        if (! mix.valid || ! ref.valid) return c;
        std::vector<float> raw;
        for (int b = 2; b <= 29; ++b) raw.push_back (mix.bandDb[(size_t) b] - ref.bandDb[(size_t) b]);   // 31.5 Hz - 16 kHz
        std::sort (raw.begin(), raw.end());
        const size_t m = raw.size() / 2;
        c.offset = raw.size() % 2 == 0 ? 0.5f * (raw[m - 1] + raw[m]) : raw[m];
        for (int b = 0; b < kNumBands; ++b) c.band[(size_t) b] = mix.bandDb[(size_t) b] - ref.bandDb[(size_t) b] - c.offset;
        for (int s = 0; s < kNumSummary; ++s) c.summary[(size_t) s] = mix.summaryDb[(size_t) s] - ref.summaryDb[(size_t) s] - c.offset;
        return c;
    }

    Curve Curve::fromPowers (const std::array<double, kNumBands>& p)
    {
        Curve c;
        const double k = kWeightedSum (p);
        if (k <= 1.0e-14) return c;
        const float ref = powerToDb (k);
        for (int b = 0; b < kNumBands; ++b)
            c.bandDb[(size_t) b] = powerToDb (p[(size_t) b]) - ref;
        for (int s = 0; s < kNumSummary; ++s)
        {
            double sum = 0;
            for (int b = summaryBandRange (s).first; b <= summaryBandRange (s).second; ++b) sum += p[(size_t) b];
            c.summaryDb[(size_t) s] = powerToDb (sum) - ref;
        }
        c.valid = true;
        return c;
    }
}
