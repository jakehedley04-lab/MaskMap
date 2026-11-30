#include "MixAnalyser.h"
#include <algorithm>

namespace mm
{
juce::String Curve::toString() const
{
    if (! valid)
        return {};
    juce::StringArray parts;
    parts.add (juce::String (lufs, 3));
    parts.add (juce::String (seconds, 2));
    for (auto v : db)
        parts.add (juce::String (v, 3));
    return parts.joinIntoString (",");
}

Curve Curve::fromString (const juce::String& s)
{
    Curve c;
    auto parts = juce::StringArray::fromTokens (s, ",", "");
    if (parts.size() != kNumBands + 2)
        return c;
    c.lufs = parts[0].getFloatValue();
    c.seconds = parts[1].getDoubleValue();
    for (int b = 0; b < kNumBands; ++b)
        c.db[(size_t) b] = parts[b + 2].getFloatValue();
    c.valid = true;
    return c;
}

Curve Curve::average (const std::vector<Curve>& curves)
{
    Curve out;
    out.lufs = 0.0f;
    int n = 0;
    for (auto& c : curves)
    {
        if (! c.valid)
            continue;
        for (int b = 0; b < kNumBands; ++b)
            out.db[(size_t) b] += c.db[(size_t) b];
        out.lufs += c.lufs;
        out.seconds += c.seconds;
        ++n;
    }
    if (n == 0)
        return {};
    for (auto& v : out.db)
        v /= (float) n;
    out.lufs = out.lufs / (float) n;
    out.valid = true;
    return out;
}

void MixAnalyser::prepare (double sr, int numChannels)
{
    sampleRate = sr;
    const int order = BandAnalyser::fftOrderFor (sr);
    bands.prepare (sr, order, (1 << order) / 2, juce::jmin (2, numChannels));
    meter.prepare (sr, numChannels);
    subBlockLen = juce::jmax (1, (int) std::lround (sr * 0.1));
    samplesSeen = 0;
    subBlocksSeen = 0;
    frames.clear();
    blocks.clear();
}

void MixAnalyser::process (const float* const* ch, int numCh, int n, double startTime)
{
    const auto base = samplesSeen;
    const double halfWindow = bands.getFftSize() * 0.5 / sampleRate;
    bands.push (ch, numCh, n, [&] (juce::int64 endSample, const BandArray& p)
    {
        SpectrumFrame f;
        f.time = startTime + (double) (endSample - base) / sampleRate - halfWindow;
        f.clock = (double) endSample / sampleRate - halfWindow;
        f.power = p;
        frames.push_back (f);
    });

    const int made = meter.process (ch, numCh, n, subBuf.data(), (int) subBuf.size());
    // the sub-blocks completed in this call end at (k+1)*subBlockLen in absolute samples
    for (int i = 0; i < made; ++i)
    {
        ++subBlocksSeen;
        const auto endSample = subBlocksSeen * subBlockLen;
        LoudBlock b;
        b.time = startTime + (double) (endSample - base) / sampleRate;
        b.clock = (double) endSample / sampleRate;
        b.meanPower = subBuf[(size_t) i].meanPower;
        b.sumPower = subBuf[(size_t) i].sumPower;
        blocks.push_back (b);
    }
    samplesSeen += n;
}

void MixAnalyser::pruneBeforeClock (double t)
{
    while (! frames.empty() && frames.front().clock < t)
        frames.pop_front();
    while (! blocks.empty() && blocks.front().clock < t - 3.5)
        blocks.pop_front();
}

Curve computeCurve (const std::deque<SpectrumFrame>& frames, const std::deque<LoudBlock>& blocks,
                    const TimeFilter& includeClock, const TimeFilter& includeTime)
{
    Curve c;
    if (frames.empty() || blocks.empty())
        return c;

    // Sorted copy of the blocks we care about, with prefix sums for short-term lookups.
    std::vector<const LoudBlock*> sorted;
    sorted.reserve (blocks.size());
    for (auto& b : blocks)
        sorted.push_back (&b);
    std::stable_sort (sorted.begin(), sorted.end(), [] (auto* a, auto* b) { return a->clock < b->clock; });
    std::vector<double> prefix (sorted.size() + 1, 0.0);
    for (size_t i = 0; i < sorted.size(); ++i)
        prefix[i + 1] = prefix[i] + sorted[i]->meanPower;

    auto shortTermAt = [&] (double t)
    {
        auto upper = std::upper_bound (sorted.begin(), sorted.end(), t, [] (double v, auto* b) { return v < b->clock; });
        auto lower = std::upper_bound (sorted.begin(), sorted.end(), t - 3.0, [] (double v, auto* b) { return v < b->clock; });
        const auto i1 = (size_t) (upper - sorted.begin()), i0 = (size_t) (lower - sorted.begin());
        if (i1 <= i0)
            return -200.0;
        return LoudnessMeter::powerToLufs ((prefix[i1] - prefix[i0]) / (double) (i1 - i0));
    };

    // Integrated loudness for the selected range (mean-channel power, so mono and stereo compare fairly).
    std::vector<double> sub, subSum;
    for (auto* b : sorted)
        if ((! includeClock || includeClock (b->clock)) && (! includeTime || includeTime (b->time)))
        {
            sub.push_back (b->meanPower);
            subSum.push_back (b->sumPower);
        }
    const double normLufs = LoudnessMeter::integratedLufs (sub);
    if (normLufs < -150.0)
        return c;

    std::array<double, kNumBands> acc {};
    int used = 0;
    double lastT = -1e9;
    double hop = 0;
    for (auto& f : frames)
    {
        if ((includeClock && ! includeClock (f.clock)) || (includeTime && ! includeTime (f.time)))
            continue;
        if (lastT > -1e8 && f.clock > lastT)
            hop = (hop > 0 ? hop * 0.9 + (f.clock - lastT) * 0.1 : f.clock - lastT);
        lastT = f.clock;
        double framePower = 0;
        for (auto v : f.power)
            framePower += v;
        if (shortTermAt (f.clock) < -60.0 || LoudnessMeter::powerToLufs (framePower) < -60.0)
            continue;  // skip silent / near-silent frames (short-term, or the frame itself is near-silent)
        for (int b = 0; b < kNumBands; ++b)
            acc[(size_t) b] += f.power[(size_t) b];
        ++used;
    }
    if (used == 0)
        return c;

    for (int b = 0; b < kNumBands; ++b)
        c.db[(size_t) b] = powerToDb (acc[(size_t) b] / used) - (float) normLufs;
    c.lufs = (float) LoudnessMeter::integratedLufs (subSum);
    c.seconds = used * (hop > 0 ? hop : 0.0427);
    c.valid = true;
    return c;
}
} // namespace mm
