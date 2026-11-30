#pragma once

#include <vector>
#include <array>
#include <cmath>

namespace mm
{
struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z1 = 0, z2 = 0;

    inline double process (double x) noexcept
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
    void reset() noexcept { z1 = z2 = 0; }
};

/** ITU-R BS.1770 K-weighted loudness meter.
    Produces 100 ms sub-block powers (K-weighted mean square, summed over channels and
    also averaged over channels). 400 ms gating blocks = 4 consecutive sub-blocks. */
class LoudnessMeter
{
public:
    static constexpr int kMaxChannels = 8;

    void prepare (double sampleRate, int numChannels);
    void reset();

    struct SubBlock
    {
        double sumPower;   // BS.1770 channel sum (G = 1 for all channels)
        double meanPower;  // average over channels (used for mono/stereo independent normalisation)
    };

    /** Feeds audio; returns the number of completed sub-blocks written to out (max outCapacity). */
    int process (const float* const* channels, int numChannels, int numSamples, SubBlock* out, int outCapacity);

    static double powerToLufs (double p) { return p > 1.0e-20 ? -0.691 + 10.0 * std::log10 (p) : -200.0; }

    /** Gated integrated loudness (abs gate -70 LUFS, relative gate -10 LU) from 100 ms sub-block powers. */
    static double integratedLufs (const std::vector<double>& subBlockPowers);

    static void makeKWeighting (double sampleRate, Biquad& shelf, Biquad& highPass);

private:
    std::array<Biquad, kMaxChannels> shelf, hp;
    std::array<double, kMaxChannels> acc {};
    int channels = 0, subBlockLen = 4800, counter = 0;
};

/** Running short-term (3 s) loudness from sub-block powers. */
class ShortTermTracker
{
public:
    void reset() { pos = 0; filled = 0; sum = 0; ring.fill (0); }
    void push (double power)
    {
        sum -= ring[(size_t) pos];
        ring[(size_t) pos] = power;
        sum += power;
        pos = (pos + 1) % 30;
        filled = filled < 30 ? filled + 1 : 30;
    }
    double lufs() const { return filled == 0 ? -200.0 : LoudnessMeter::powerToLufs (juce_max0 (sum) / filled); }

private:
    static double juce_max0 (double v) { return v < 0 ? 0 : v; }
    std::array<double, 30> ring {};
    int pos = 0, filled = 0;
    double sum = 0;
};
} // namespace mm
