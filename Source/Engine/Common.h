#pragma once

#include <atomic>
#include <vector>
#include <juce_audio_basics/juce_audio_basics.h>

namespace maskmap
{
    /** What the DAW's transport is doing, read once per audio block. */
    struct PlayInfo
    {
        bool playing = true;
        double timeSec = 0.0;
    };

    /** Lock-free single-producer/single-consumer sample FIFO (audio thread
        writes, background thread reads). Allocated once in prepare(). */
    class SampleFifo
    {
    public:
        void prepare (int channels, int capacity)
        {
            numChannels = channels;
            storage.setSize (channels, capacity, false, true, false);
            fifo.setTotalSize (capacity);
            fifo.reset();
        }

        void reset() { fifo.reset(); }

        /** Audio thread. Drops samples if the reader has fallen behind. */
        void push (const float* const* channelData, int numSamples) noexcept
        {
            int s1, n1, s2, n2;
            fifo.prepareToWrite (numSamples, s1, n1, s2, n2);
            for (int ch = 0; ch < numChannels; ++ch)
            {
                if (n1 > 0) juce::FloatVectorOperations::copy (storage.getWritePointer (ch, s1), channelData[ch], n1);
                if (n2 > 0) juce::FloatVectorOperations::copy (storage.getWritePointer (ch, s2), channelData[ch] + n1, n2);
            }
            fifo.finishedWrite (n1 + n2);
        }

        int getNumReady() const noexcept { return fifo.getNumReady(); }

        /** Background thread. */
        int pull (float* const* dest, int maxSamples) noexcept
        {
            int s1, n1, s2, n2;
            fifo.prepareToRead (maxSamples, s1, n1, s2, n2);
            for (int ch = 0; ch < numChannels; ++ch)
            {
                if (n1 > 0) juce::FloatVectorOperations::copy (dest[ch], storage.getReadPointer (ch, s1), n1);
                if (n2 > 0) juce::FloatVectorOperations::copy (dest[ch] + n1, storage.getReadPointer (ch, s2), n2);
            }
            fifo.finishedRead (n1 + n2);
            return n1 + n2;
        }

    private:
        int numChannels = 1;
        juce::AbstractFifo fifo { 1 };
        juce::AudioBuffer<float> storage;
    };

    /** 2x decimator (windowed-sinc low-pass + drop every other sample) for
        analysing high sample rates. Background thread only. */
    class Decimator2
    {
    public:
        Decimator2()
        {
            constexpr int N = taps;
            double sum = 0;
            for (int i = 0; i < N; ++i)
            {
                const double m = i - (N - 1) / 2.0, fc = 0.225; // cutoff relative to input rate
                const double sinc = m == 0 ? 2 * fc : std::sin (2 * 3.14159265358979 * fc * m) / (3.14159265358979 * m);
                const double win = 0.42 - 0.5 * std::cos (2 * 3.14159265358979 * i / (N - 1)) + 0.08 * std::cos (4 * 3.14159265358979 * i / (N - 1));
                h[(size_t) i] = (float) (sinc * win);
                sum += h[(size_t) i];
            }
            for (auto& v : h) v = (float) (v / sum);
        }

        void reset() { hist.fill (0.0f); pos = 0; phase = 0; }

        /** Returns number of output samples written. In-place safe. */
        int process (const float* in, int n, float* out) noexcept
        {
            int o = 0;
            for (int i = 0; i < n; ++i)
            {
                hist[(size_t) pos] = in[i];
                pos = (pos + 1) % taps;
                if ((phase++ & 1) == 0) continue;
                float acc = 0;
                for (int k = 0; k < taps; ++k)
                    acc += h[(size_t) k] * hist[(size_t) ((pos + k) % taps)];
                out[o++] = acc;
            }
            return o;
        }

    private:
        static constexpr int taps = 23;
        std::array<float, taps> h {}, hist {};
        int pos = 0;
        unsigned phase = 0;
    };
}
