#pragma once

#include "Bands.h"
#include <juce_dsp/juce_dsp.h>
#include <memory>

namespace mm
{
/** FFT based 1/3-octave band analyser (Hann window, configurable hop).
    Output band values are linear power, calibrated so the sum over all bins equals
    the mean square of the signal. Multi-channel input is power-averaged over channels.
    Not real-time safe in prepare(); push() never allocates. Used on background threads. */
class BandAnalyser
{
public:
    static constexpr int kMaxChannels = 2;

    void prepare (double sampleRate, int fftOrder, int hopSize, int numChannels);
    bool isPrepared() const { return fft != nullptr; }
    double getSampleRate() const { return sampleRate; }
    int getFftSize() const { return fftSize; }
    int getHop() const { return hop; }

    /** Pushes samples; for every completed frame calls onFrame (endSampleIndex, const BandArray& power). */
    template <typename Fn>
    void push (const float* const* ch, int numCh, int numSamples, Fn&& onFrame)
    {
        numCh = juce::jlimit (1, channels, numCh);
        for (int i = 0; i < numSamples; ++i)
        {
            for (int c = 0; c < channels; ++c)
                ring[(size_t) c][(size_t) writePos] = ch[juce::jmin (c, numCh - 1)][i];
            writePos = (writePos + 1) & (fftSize - 1);
            ++totalSamples;
            if (++sinceFrame >= hop && totalSamples >= fftSize)
            {
                sinceFrame = 0;
                computeFrame();
                onFrame (totalSamples, bands);
            }
        }
    }

    /** Suggested FFT order for a given sample rate so the window is ~85 ms (4096 @ 48 kHz). */
    static int fftOrderFor (double sampleRate);

private:
    void computeFrame();

    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> window, fftBuf, power;
    std::array<std::vector<float>, kMaxChannels> ring;
    BinWeights weights;
    BandArray bands {};
    double sampleRate = 48000.0, scale = 1.0;
    int fftSize = 4096, hop = 2048, channels = 1, writePos = 0, sinceFrame = 0;
    juce::int64 totalSamples = 0;
};
} // namespace mm
