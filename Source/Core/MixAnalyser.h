#pragma once

#include "BandAnalyser.h"
#include "Loudness.h"
#include <deque>
#include <functional>

namespace mm
{
struct SpectrumFrame
{
    double time = 0;     // host timeline seconds, centre of the FFT window
    double clock = 0;    // monotonic seconds since the analyser was prepared
    BandArray power {};  // linear band powers
};

struct LoudBlock
{
    double time = 0;      // host timeline seconds, end of the 100 ms sub-block
    double clock = 0;     // monotonic seconds
    double meanPower = 0; // K-weighted mean square averaged over channels
    double sumPower = 0;  // BS.1770 channel sum
};

/** Long-term-average-spectrum curve, loudness normalised (dB relative to the integrated loudness). */
struct Curve
{
    BandArray db {};
    float lufs = -200.0f;   // BS.1770 integrated loudness of the analysed material
    bool valid = false;
    double seconds = 0;     // amount of non-silent material analysed

    juce::String toString() const;
    static Curve fromString (const juce::String&);
    static Curve average (const std::vector<Curve>&);
};

/** Runs the 1/3-octave FFT analysis (4096 pt Hann, 50% overlap) and BS.1770 loudness
    side by side, time-stamping everything so curves can be built for any time range. */
class MixAnalyser
{
public:
    void prepare (double sampleRate, int numChannels);
    bool isPrepared() const { return bands.isPrepared(); }
    double getSampleRate() const { return sampleRate; }

    /** startTime = timeline position (s) of the first sample. Appends to frames / blocks. */
    void process (const float* const* ch, int numCh, int numSamples, double startTime);

    std::deque<SpectrumFrame> frames;
    std::deque<LoudBlock> blocks;

    /** Drops data older than the given monotonic clock time. */
    void pruneBeforeClock (double clock);
    double getClock() const { return (double) samplesSeen / sampleRate; }

private:
    BandAnalyser bands;
    LoudnessMeter meter;
    std::array<LoudnessMeter::SubBlock, 64> subBuf {};
    double sampleRate = 48000.0;
    juce::int64 samplesSeen = 0, subBlocksSeen = 0;
    int subBlockLen = 4800;
};

using TimeFilter = std::function<bool (double)>;

/** Builds a loudness-normalised curve. Frames whose short-term loudness is below -60 LUFS are skipped.
    includeClock filters on the monotonic clock, includeTime on the host timeline (both optional). */
Curve computeCurve (const std::deque<SpectrumFrame>& frames, const std::deque<LoudBlock>& blocks,
                    const TimeFilter& includeClock = {}, const TimeFilter& includeTime = {});
} // namespace mm
