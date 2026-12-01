#pragma once

#include <array>
#include <cmath>
#include <algorithm>
#include <vector>

// Small, real-time-safe DSP helpers shared by every part of MaskMap.
namespace maskmap
{
    constexpr float  kMinDb = -120.0f;
    constexpr double kPi    = 3.14159265358979323846;

    inline float powerToDb (double p) noexcept      { return p > 1.0e-12 ? (float) (10.0 * std::log10 (p)) : kMinDb; }
    inline double dbToPower (double db) noexcept    { return std::pow (10.0, db / 10.0); }
    inline float dbToGain (float db) noexcept       { return std::pow (10.0f, db / 20.0f); }
    inline float msToLufs (double meanSquare) noexcept { return meanSquare > 1.0e-12 ? (float) (-0.691 + 10.0 * std::log10 (meanSquare)) : -120.0f; }

    //==========================================================================
    struct BiquadCoeffs
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;

        /** Gain of the filter in dB at a frequency. */
        double magnitudeDb (double freq, double sampleRate) const noexcept
        {
            const double w = 2.0 * kPi * freq / sampleRate;
            const double c1 = std::cos (w), s1 = std::sin (w), c2 = std::cos (2 * w), s2 = std::sin (2 * w);
            const double nr = b0 + b1 * c1 + b2 * c2, ni = -(b1 * s1 + b2 * s2);
            const double dr = 1 + a1 * c1 + a2 * c2,  di = -(a1 * s1 + a2 * s2);
            const double num = nr * nr + ni * ni, den = dr * dr + di * di;
            return den > 0 && num > 0 ? 10.0 * std::log10 (num / den) : -200.0;
        }
    };

    struct BiquadState
    {
        double z1 = 0, z2 = 0;
        void reset() noexcept { z1 = z2 = 0; }

        inline float process (const BiquadCoeffs& c, float xf) noexcept
        {
            const double x = xf;
            const double y = c.b0 * x + z1;
            z1 = c.b1 * x - c.a1 * y + z2;
            z2 = c.b2 * x - c.a2 * y;
            return (float) y;
        }

        void processBlock (const BiquadCoeffs& c, float* data, int n) noexcept
        {
            for (int i = 0; i < n; ++i)
                data[i] = process (c, data[i]);
            // flush denormals
            if (std::abs (z1) < 1.0e-20) z1 = 0;
            if (std::abs (z2) < 1.0e-20) z2 = 0;
        }
    };

    // RBJ "Audio EQ cookbook" designs (minimum phase, zero latency).
    namespace design
    {
        inline BiquadCoeffs normalise (double b0, double b1, double b2, double a0, double a1, double a2) noexcept
        {
            BiquadCoeffs c;
            c.b0 = b0 / a0; c.b1 = b1 / a0; c.b2 = b2 / a0; c.a1 = a1 / a0; c.a2 = a2 / a0;
            return c;
        }

        inline double clampFreq (double f, double sr) noexcept { return std::clamp (f, 5.0, sr * 0.49); }

        inline BiquadCoeffs peak (double sr, double f, double q, double gainDb) noexcept
        {
            f = clampFreq (f, sr);
            const double A = std::pow (10.0, gainDb / 40.0), w = 2 * kPi * f / sr, al = std::sin (w) / (2 * q), cw = std::cos (w);
            return normalise (1 + al * A, -2 * cw, 1 - al * A, 1 + al / A, -2 * cw, 1 - al / A);
        }

        inline BiquadCoeffs lowShelf (double sr, double f, double q, double gainDb) noexcept
        {
            f = clampFreq (f, sr);
            const double A = std::pow (10.0, gainDb / 40.0), w = 2 * kPi * f / sr, cw = std::cos (w), al = std::sin (w) / (2 * q), sA = 2 * std::sqrt (A) * al;
            return normalise (A * ((A + 1) - (A - 1) * cw + sA), 2 * A * ((A - 1) - (A + 1) * cw), A * ((A + 1) - (A - 1) * cw - sA),
                              (A + 1) + (A - 1) * cw + sA, -2 * ((A - 1) + (A + 1) * cw), (A + 1) + (A - 1) * cw - sA);
        }

        inline BiquadCoeffs highShelf (double sr, double f, double q, double gainDb) noexcept
        {
            f = clampFreq (f, sr);
            const double A = std::pow (10.0, gainDb / 40.0), w = 2 * kPi * f / sr, cw = std::cos (w), al = std::sin (w) / (2 * q), sA = 2 * std::sqrt (A) * al;
            return normalise (A * ((A + 1) + (A - 1) * cw + sA), -2 * A * ((A - 1) + (A + 1) * cw), A * ((A + 1) + (A - 1) * cw - sA),
                              (A + 1) - (A - 1) * cw + sA, 2 * ((A - 1) - (A + 1) * cw), (A + 1) - (A - 1) * cw - sA);
        }

        inline BiquadCoeffs highPass (double sr, double f, double q) noexcept
        {
            f = clampFreq (f, sr);
            const double w = 2 * kPi * f / sr, cw = std::cos (w), al = std::sin (w) / (2 * q);
            return normalise ((1 + cw) / 2, -(1 + cw), (1 + cw) / 2, 1 + al, -2 * cw, 1 - al);
        }

        inline BiquadCoeffs lowPass (double sr, double f, double q) noexcept
        {
            f = clampFreq (f, sr);
            const double w = 2 * kPi * f / sr, cw = std::cos (w), al = std::sin (w) / (2 * q);
            return normalise ((1 - cw) / 2, 1 - cw, (1 - cw) / 2, 1 + al, -2 * cw, 1 - al);
        }

        inline BiquadCoeffs bandPass (double sr, double f, double q) noexcept
        {
            f = clampFreq (f, sr);
            const double w = 2 * kPi * f / sr, cw = std::cos (w), al = std::sin (w) / (2 * q);
            return normalise (al, 0, -al, 1 + al, -2 * cw, 1 - al);
        }

        // ITU-R BS.1770 K-weighting for any sample rate (same maths as libebur128).
        inline BiquadCoeffs kPreFilter (double sr) noexcept
        {
            const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
            const double K = std::tan (kPi * f0 / sr), Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416);
            const double a0 = 1.0 + K / Q + K * K;
            BiquadCoeffs c;
            c.b0 = (Vh + Vb * K / Q + K * K) / a0;
            c.b1 = 2.0 * (K * K - Vh) / a0;
            c.b2 = (Vh - Vb * K / Q + K * K) / a0;
            c.a1 = 2.0 * (K * K - 1.0) / a0;
            c.a2 = (1.0 - K / Q + K * K) / a0;
            return c;
        }

        inline BiquadCoeffs kRlbFilter (double sr) noexcept
        {
            const double f0 = 38.13547087602444, Q = 0.5003270373238773;
            const double K = std::tan (kPi * f0 / sr);
            const double a0 = 1.0 + K / Q + K * K;
            BiquadCoeffs c;
            c.b0 = 1.0; c.b1 = -2.0; c.b2 = 1.0;
            c.a1 = 2.0 * (K * K - 1.0) / a0;
            c.a2 = (1.0 - K / Q + K * K) / a0;
            return c;
        }
    }

    //==========================================================================
    /** Integrated loudness (BS.1770 gating) built from 100 ms mean-square
        blocks. 400 ms gating blocks with 75% overlap are formed from 4
        consecutive 100 ms blocks. Uses a histogram, so memory is fixed. */
    class LoudnessAccumulator
    {
    public:
        static constexpr int numBins = 900;           // -70 .. +20 LUFS in 0.1 steps
        static constexpr float minLufs = -70.0f, step = 0.1f;

        void reset() noexcept { counts.fill (0); powers.fill (0); recent.fill (0); recentCount = 0; recentPos = 0; }

        /** ms = sum over channels of K-weighted mean square for one 100 ms block. */
        void add100ms (double ms, double weight = 1.0) noexcept
        {
            recent[(size_t) recentPos] = ms;
            recentPos = (recentPos + 1) % 30;
            recentCount = std::min (recentCount + 1, 30);
            if (recentCount < 4) return;

            double sum = 0;
            for (int i = 1; i <= 4; ++i)
                sum += recent[(size_t) ((recentPos - i + 30) % 30)];
            addGatingBlock (sum / 4.0, weight);
        }

        void addGatingBlock (double ms, double weight = 1.0) noexcept
        {
            const float l = msToLufs (ms);
            if (l <= minLufs) return;
            const int bin = std::clamp ((int) ((l - minLufs) / step), 0, numBins - 1);
            counts[(size_t) bin] += weight;
            powers[(size_t) bin] += ms * weight;
        }

        /** Multiply all history by a factor (for slowly-forgetting accumulators). */
        void decay (double factor) noexcept
        {
            for (int i = 0; i < numBins; ++i) { counts[(size_t) i] *= factor; powers[(size_t) i] *= factor; }
        }

        float integratedLufs() const noexcept
        {
            double c = 0, p = 0;
            for (int i = 0; i < numBins; ++i) { c += counts[(size_t) i]; p += powers[(size_t) i]; }
            if (c <= 0) return -120.0f;
            const float relGate = msToLufs (p / c) - 10.0f;
            const int startBin = std::clamp ((int) ((relGate - minLufs) / step), 0, numBins - 1);
            c = p = 0;
            for (int i = startBin; i < numBins; ++i) { c += counts[(size_t) i]; p += powers[(size_t) i]; }
            return c > 0 ? msToLufs (p / c) : -120.0f;
        }

        /** Short-term (3 s) loudness of the most recent blocks. */
        float shortTermLufs() const noexcept
        {
            if (recentCount == 0) return -120.0f;
            double s = 0;
            for (int i = 0; i < recentCount; ++i) s += recent[(size_t) i];
            return msToLufs (s / recentCount);
        }

        double totalWeight() const noexcept { double c = 0; for (auto v : counts) c += v; return c; }

    private:
        std::array<double, numBins> counts {}, powers {};
        std::array<double, 30> recent {};
        int recentCount = 0, recentPos = 0;
    };
}
