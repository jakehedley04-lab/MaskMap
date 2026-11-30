#include "EqDesign.h"
#include <cmath>

namespace mm
{
std::complex<double> BiquadCoeffs::response (double freq, double sr) const
{
    const double w = 2.0 * juce::MathConstants<double>::pi * freq / sr;
    const std::complex<double> z1 = std::polar (1.0, -w), z2 = std::polar (1.0, -2.0 * w);
    return (b0 + b1 * z1 + b2 * z2) / (1.0 + a1 * z1 + a2 * z2);
}

double BiquadCoeffs::magnitudeDb (double freq, double sr) const
{
    return 20.0 * std::log10 (juce::jmax (1.0e-12, std::abs (response (freq, sr))));
}

BiquadCoeffs designBand (const EqBand& band, double sr)
{
    if (! band.on)
        return BiquadCoeffs::identity();

    const double f0 = juce::jlimit (10.0, sr * 0.49, (double) band.freq);
    const double Q = juce::jlimit (0.05, 40.0, (double) band.q);
    const double w0 = 2.0 * juce::MathConstants<double>::pi * f0 / sr;
    const double cw = std::cos (w0), sw = std::sin (w0);
    const double alpha = sw / (2.0 * Q);
    const double A = std::pow (10.0, band.gain / 40.0);
    double b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;

    switch (band.type)
    {
        case BandType::Bell:
            b0 = 1 + alpha * A; b1 = -2 * cw; b2 = 1 - alpha * A;
            a0 = 1 + alpha / A; a1 = -2 * cw; a2 = 1 - alpha / A;
            break;
        case BandType::LowShelf:
        {
            // shelf slope S derived from Q (Q = 0.707 => S = 1)
            const double sq = 2.0 * std::sqrt (A) * alpha;
            b0 = A * ((A + 1) - (A - 1) * cw + sq);
            b1 = 2 * A * ((A - 1) - (A + 1) * cw);
            b2 = A * ((A + 1) - (A - 1) * cw - sq);
            a0 = (A + 1) + (A - 1) * cw + sq;
            a1 = -2 * ((A - 1) + (A + 1) * cw);
            a2 = (A + 1) + (A - 1) * cw - sq;
            break;
        }
        case BandType::HighShelf:
        {
            const double sq = 2.0 * std::sqrt (A) * alpha;
            b0 = A * ((A + 1) + (A - 1) * cw + sq);
            b1 = -2 * A * ((A - 1) + (A + 1) * cw);
            b2 = A * ((A + 1) + (A - 1) * cw - sq);
            a0 = (A + 1) - (A - 1) * cw + sq;
            a1 = 2 * ((A - 1) - (A + 1) * cw);
            a2 = (A + 1) - (A - 1) * cw - sq;
            break;
        }
        case BandType::LowCut:
            b0 = (1 + cw) / 2; b1 = -(1 + cw); b2 = (1 + cw) / 2;
            a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
            break;
        case BandType::HighCut:
            b0 = (1 - cw) / 2; b1 = 1 - cw; b2 = (1 - cw) / 2;
            a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
            break;
        case BandType::DynamicBell:
            // constant 0 dB peak gain band-pass
            b0 = alpha; b1 = 0; b2 = -alpha;
            a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
            break;
    }

    BiquadCoeffs c;
    c.b0 = b0 / a0; c.b1 = b1 / a0; c.b2 = b2 / a0; c.a1 = a1 / a0; c.a2 = a2 / a0;
    return c;
}

double bandResponseDb (const EqBand& band, double freq, double sr, float dynGainDb)
{
    if (! band.isActive())
        return 0.0;
    const auto c = designBand (band, sr);
    if (band.type == BandType::DynamicBell)
    {
        const double k = std::pow (10.0, dynGainDb / 20.0) - 1.0;
        const auto h = 1.0 + k * c.response (freq, sr);
        return 20.0 * std::log10 (juce::jmax (1.0e-12, std::abs (h)));
    }
    return c.magnitudeDb (freq, sr);
}

double bandResponseDb (const EqBand& band, double freq, double sr)
{
    return bandResponseDb (band, freq, sr, band.gain);
}

double eqResponseDb (const EqSettings& eq, double freq, double sr)
{
    double sum = 0;
    for (auto& b : eq.bands)
        sum += bandResponseDb (b, freq, sr);
    return sum;
}
} // namespace mm
