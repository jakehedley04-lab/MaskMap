#include "Loudness.h"
#include <algorithm>

namespace mm
{
void LoudnessMeter::makeKWeighting (double fs, Biquad& shelfOut, Biquad& hpOut)
{
    // Coefficients for an arbitrary sample rate (as in libebur128), matching BS.1770 at 48 kHz.
    const double pi = 3.14159265358979323846;
    {
        const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
        const double K = std::tan (pi * f0 / fs);
        const double Vh = std::pow (10.0, G / 20.0);
        const double Vb = std::pow (Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        shelfOut.b0 = (Vh + Vb * K / Q + K * K) / a0;
        shelfOut.b1 = 2.0 * (K * K - Vh) / a0;
        shelfOut.b2 = (Vh - Vb * K / Q + K * K) / a0;
        shelfOut.a1 = 2.0 * (K * K - 1.0) / a0;
        shelfOut.a2 = (1.0 - K / Q + K * K) / a0;
    }
    {
        const double f0 = 38.13547087602444, Q = 0.5003270373238773;
        const double K = std::tan (pi * f0 / fs);
        const double a0 = 1.0 + K / Q + K * K;
        hpOut.b0 = 1.0;
        hpOut.b1 = -2.0;
        hpOut.b2 = 1.0;
        hpOut.a1 = 2.0 * (K * K - 1.0) / a0;
        hpOut.a2 = (1.0 - K / Q + K * K) / a0;
    }
    shelfOut.reset();
    hpOut.reset();
}

void LoudnessMeter::prepare (double sampleRate, int numChannels)
{
    channels = std::min (numChannels, kMaxChannels);
    subBlockLen = std::max (1, (int) std::lround (sampleRate * 0.1));
    for (int c = 0; c < kMaxChannels; ++c)
        makeKWeighting (sampleRate, shelf[(size_t) c], hp[(size_t) c]);
    reset();
}

void LoudnessMeter::reset()
{
    for (int c = 0; c < kMaxChannels; ++c)
    {
        shelf[(size_t) c].reset();
        hp[(size_t) c].reset();
    }
    acc.fill (0);
    counter = 0;
}

int LoudnessMeter::process (const float* const* ch, int numCh, int n, SubBlock* out, int cap)
{
    numCh = std::min (numCh, channels);
    int produced = 0;
    int i = 0;
    while (i < n)
    {
        const int todo = std::min (n - i, subBlockLen - counter);
        for (int c = 0; c < numCh; ++c)
        {
            auto& s = shelf[(size_t) c];
            auto& h = hp[(size_t) c];
            double a = 0;
            const float* x = ch[c] + i;
            for (int k = 0; k < todo; ++k)
            {
                const double y = h.process (s.process ((double) x[k]));
                a += y * y;
            }
            acc[(size_t) c] += a;
        }
        counter += todo;
        i += todo;
        if (counter >= subBlockLen)
        {
            double sum = 0;
            for (int c = 0; c < numCh; ++c)
                sum += acc[(size_t) c] / subBlockLen;
            if (produced < cap)
                out[produced++] = { sum, numCh > 0 ? sum / numCh : 0.0 };
            acc.fill (0);
            counter = 0;
        }
    }
    return produced;
}

double LoudnessMeter::integratedLufs (const std::vector<double>& sub)
{
    if (sub.size() < 4)
    {
        if (sub.empty())
            return -200.0;
        double s = 0;
        for (auto p : sub) s += p;
        return powerToLufs (s / (double) sub.size());
    }

    std::vector<double> blocks;
    blocks.reserve (sub.size());
    for (size_t i = 3; i < sub.size(); ++i)
        blocks.push_back ((sub[i] + sub[i - 1] + sub[i - 2] + sub[i - 3]) * 0.25);

    const double absGate = std::pow (10.0, (-70.0 + 0.691) / 10.0);
    double sum = 0;
    int count = 0;
    for (auto b : blocks)
        if (b > absGate) { sum += b; ++count; }
    if (count == 0)
        return -200.0;

    const double relGate = (sum / count) * std::pow (10.0, -10.0 / 10.0);
    double sum2 = 0;
    int count2 = 0;
    for (auto b : blocks)
        if (b > absGate && b > relGate) { sum2 += b; ++count2; }
    return count2 == 0 ? -200.0 : powerToLufs (sum2 / count2);
}
} // namespace mm
