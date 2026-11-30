#include "BandAnalyser.h"

namespace mm
{
int BandAnalyser::fftOrderFor (double sr)
{
    // 4096 at 44.1/48k, 8192 at 88.2/96k, 16384 at 176.4/192k
    if (sr > 140000.0) return 14;
    if (sr > 70000.0) return 13;
    return 12;
}

void BandAnalyser::prepare (double sr, int order, int hopSize, int numChannels)
{
    sampleRate = sr;
    fftSize = 1 << order;
    hop = juce::jmax (1, hopSize);
    channels = juce::jlimit (1, kMaxChannels, numChannels);
    fft = std::make_unique<juce::dsp::FFT> (order);
    window.assign ((size_t) fftSize, 0.0f);
    juce::dsp::WindowingFunction<float>::fillWindowingTables (window.data(), (size_t) fftSize,
                                                              juce::dsp::WindowingFunction<float>::hann, false);
    double sumW2 = 0;
    for (auto w : window)
        sumW2 += (double) w * w;
    scale = 1.0 / ((double) fftSize * sumW2);
    fftBuf.assign ((size_t) fftSize * 2, 0.0f);
    power.assign ((size_t) fftSize / 2 + 1, 0.0f);
    for (auto& r : ring)
        r.assign ((size_t) fftSize, 0.0f);
    weights = makeBinWeights (sr, fftSize);
    writePos = 0;
    sinceFrame = 0;
    totalSamples = 0;
}

void BandAnalyser::computeFrame()
{
    std::fill (power.begin(), power.end(), 0.0f);
    for (int c = 0; c < channels; ++c)
    {
        const auto& r = ring[(size_t) c];
        for (int i = 0; i < fftSize; ++i)
            fftBuf[(size_t) i] = r[(size_t) ((writePos + i) & (fftSize - 1))] * window[(size_t) i];
        std::fill (fftBuf.begin() + fftSize, fftBuf.end(), 0.0f);
        fft->performRealOnlyForwardTransform (fftBuf.data(), true);
        const int half = fftSize / 2;
        for (int k = 0; k <= half; ++k)
        {
            const float re = fftBuf[(size_t) (2 * k)], im = fftBuf[(size_t) (2 * k + 1)];
            const double mult = (k == 0 || k == half) ? 1.0 : 2.0;
            power[(size_t) k] += (float) ((re * re + im * im) * scale * mult / channels);
        }
    }

    for (int b = 0; b < kNumBands; ++b)
    {
        double sum = 0;
        for (auto& [bin, w] : weights.perBand[(size_t) b])
            sum += (double) power[(size_t) bin] * w;
        bands[(size_t) b] = (float) sum;
    }
}
} // namespace mm
