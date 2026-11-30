#pragma once

#include "EqTypes.h"
#include <complex>

namespace mm
{
struct BiquadCoeffs
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    static BiquadCoeffs identity() { return {}; }
    std::complex<double> response (double freq, double sampleRate) const;
    double magnitudeDb (double freq, double sampleRate) const;
};

/** Minimum-phase biquad designs (RBJ cookbook). For a dynamic bell this returns the
    constant-0dB-peak band-pass used in the parallel form y = x + (g - 1) * bp(x). */
BiquadCoeffs designBand (const EqBand& band, double sampleRate);

/** Response of one band in dB (dynamic bells use dynGainDb as the current gain). */
double bandResponseDb (const EqBand& band, double freq, double sampleRate, float dynGainDb);
double bandResponseDb (const EqBand& band, double freq, double sampleRate);

/** Response of the whole EQ (static view: dynamic bells drawn at full amount). */
double eqResponseDb (const EqSettings& eq, double freq, double sampleRate);
} // namespace mm
