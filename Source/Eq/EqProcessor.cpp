#include "EqProcessor.h"

namespace mm
{
static constexpr int kChunk = 32;

void EqProcessor::prepare (double sr, int maxBlockSize, int numChannels)
{
    sampleRate = sr;
    rampTotal = juce::jmax (1, (int) std::lround (sr * 0.02));
    fadeLen = rampTotal;
    dry.setSize (juce::jlimit (1, kMaxChannels, numChannels), juce::jmax (1, maxBlockSize), false, true, true);
    for (auto& ch : state)
        for (auto& s : ch)
            s = {};
    dynK.fill (0.0);
    dynEnv.fill (0.0);
    // per-chunk coefficients
    envAttack = 1.0 - std::exp (-(double) kChunk / (0.005 * sr));
    envRelease = std::exp (-(double) kChunk / (0.08 * sr));
    kSmooth = 1.0 - std::exp (-(double) kChunk / (0.01 * sr));
    rampPos = rampTotal;
    mix = 0.0f;
    running = false;
}

EqCoeffSnapshot EqProcessor::makeSnapshot (const EqSettings& eq, double sr, const std::array<const TriggerLevels*, kNumEqBands>& triggers)
{
    EqCoeffSnapshot s;
    for (int i = 0; i < kNumEqBands; ++i)
    {
        const auto& b = eq.bands[(size_t) i];
        if (! b.isActive())
        {
            s.c[(size_t) i] = BiquadCoeffs::identity();
            s.mode[(size_t) i] = 0;
            continue;
        }
        s.c[(size_t) i] = designBand (b, sr);
        s.mode[(size_t) i] = b.type == BandType::DynamicBell ? 2 : 1;
        s.dynGainDb[(size_t) i] = b.gain;
        s.dynThreshDb[(size_t) i] = b.threshold;
        s.trigger[(size_t) i] = b.type == BandType::DynamicBell ? triggers[(size_t) i] : nullptr;
        s.triggerLow[(size_t) i] = b.freq < 250.0f;
        s.anyActive = true;
    }
    return s;
}

void EqProcessor::publish (const EqCoeffSnapshot& s) noexcept
{
    mailbox.getWriteBuffer() = s;
    mailbox.publish();
}

void EqProcessor::setImmediate (const EqCoeffSnapshot& s) noexcept
{
    takeTarget (s);
}

void EqProcessor::takeTarget (const EqCoeffSnapshot& s) noexcept
{
    target = s;
    if (running)
    {
        // ramp from wherever we are now
        for (int i = 0; i < kNumEqBands; ++i)
        {
            from.c[(size_t) i] = current[(size_t) i];
            if (target.mode[(size_t) i] == 2 && from.mode[(size_t) i] != 2)
                dynK[(size_t) i] = 0.0;
        }
        from.mode = target.mode;
        rampPos = 0;
    }
    else
    {
        current = target.c;
        rampPos = rampTotal;
    }
}

void EqProcessor::process (juce::AudioBuffer<float>& buffer, int numSamples, bool bypass) noexcept
{
    if (mailbox.consume())
        takeTarget (mailbox.getReadBuffer());

    const bool wantActive = ! bypass && target.anyActive;
    if (! wantActive && mix <= 0.0f)
    {
        running = false;
        return; // bit-identical pass-through, no filter work at all
    }

    const int numCh = juce::jmin (buffer.getNumChannels(), kMaxChannels);
    if (! running)
    {
        // starting from silence-of-effect: clean states, jump straight to the target, fade in
        for (auto& ch : state)
            for (auto& s : ch)
                s = {};
        current = target.c;
        rampPos = rampTotal;
        for (int i = 0; i < kNumEqBands; ++i)
            dynK[(size_t) i] = 0.0;
        dynEnv.fill (0.0);
        running = true;
    }

    const float mixTarget = wantActive ? 1.0f : 0.0f;
    const float mixStep = 1.0f / (float) fadeLen;

    int pos = 0;
    while (pos < numSamples)
    {
        const int block = juce::jmin (numSamples - pos, dry.getNumSamples());
        const bool fading = mix != mixTarget;
        if (fading)
            for (int c = 0; c < numCh; ++c)
                dry.copyFrom (c, 0, buffer, c, pos, block);

        for (int s = 0; s < block; s += kChunk)
            processChunk (buffer, pos + s, juce::jmin (kChunk, block - s), numCh);

        if (fading)
        {
            float m = mix;
            for (int c = 0; c < numCh; ++c)
            {
                m = mix;
                auto* out = buffer.getWritePointer (c, pos);
                const auto* d = dry.getReadPointer (c);
                for (int i = 0; i < block; ++i)
                {
                    m = mixTarget > m ? juce::jmin (mixTarget, m + mixStep) : juce::jmax (mixTarget, m - mixStep);
                    out[i] = d[i] + m * (out[i] - d[i]);
                }
            }
            mix = m;
        }
        pos += block;
    }

    if (! wantActive && mix <= 0.0f)
        running = false;
}

void EqProcessor::processChunk (juce::AudioBuffer<float>& buffer, int start, int n, int numCh) noexcept
{
    // coefficient ramp (linear interpolation keeps each biquad inside the stability triangle)
    if (rampPos < rampTotal)
    {
        rampPos = juce::jmin (rampTotal, rampPos + n);
        const double t = (double) rampPos / rampTotal;
        for (int i = 0; i < kNumEqBands; ++i)
        {
            const auto& a = from.c[(size_t) i];
            const auto& b = target.c[(size_t) i];
            auto& c = current[(size_t) i];
            c.b0 = a.b0 + (b.b0 - a.b0) * t;
            c.b1 = a.b1 + (b.b1 - a.b1) * t;
            c.b2 = a.b2 + (b.b2 - a.b2) * t;
            c.a1 = a.a1 + (b.a1 - a.a1) * t;
            c.a2 = a.a2 + (b.a2 - a.a2) * t;
        }
    }

    for (int i = 0; i < kNumEqBands; ++i)
    {
        const auto mode = target.mode[(size_t) i];
        const auto& c = current[(size_t) i];
        const bool rampingFromOn = rampPos < rampTotal;

        if (mode == 2)
        {
            // dynamic bell: y = x + k * bp(x), k smoothed per chunk
            double peak = 0;
            const double kStart = dynK[(size_t) i];
            for (int ch = 0; ch < numCh; ++ch)
            {
                auto* x = buffer.getWritePointer (ch, start);
                auto& st = state[(size_t) ch][(size_t) i];
                for (int k = 0; k < n; ++k)
                {
                    const double in = x[k];
                    const double y = c.b0 * in + st.z1;
                    st.z1 = c.b1 * in - c.a1 * y + st.z2;
                    st.z2 = c.b2 * in - c.a2 * y;
                    bpScratch[(size_t) (ch * kChunk + k)] = y;
                    peak = juce::jmax (peak, std::abs (y));
                }
            }

            double envDb;
            if (auto* trig = target.trigger[(size_t) i])
                envDb = target.triggerLow[(size_t) i] ? trig->lowDb.load (std::memory_order_relaxed)
                                                       : trig->fullDb.load (std::memory_order_relaxed);
            else
            {
                auto& env = dynEnv[(size_t) i];
                env = peak > env ? env + (peak - env) * envAttack : env * envRelease;
                envDb = 20.0 * std::log10 (juce::jmax (1.0e-9, env));
            }
            const double amount = juce::jlimit (0.0, 1.0, (envDb - target.dynThreshDb[(size_t) i]) / 6.0);
            const double gDb = target.dynGainDb[(size_t) i] * amount;
            const double kTarget = std::pow (10.0, gDb / 20.0) - 1.0;
            const double kEnd = kStart + (kTarget - kStart) * kSmooth;
            dynK[(size_t) i] = kEnd;
            dynGainForUi[(size_t) i].store ((float) (20.0 * std::log10 (juce::jmax (1.0e-6, 1.0 + kEnd))), std::memory_order_relaxed);

            for (int ch = 0; ch < numCh; ++ch)
            {
                auto* x = buffer.getWritePointer (ch, start);
                for (int k = 0; k < n; ++k)
                {
                    const double kk = kStart + (kEnd - kStart) * (double) (k + 1) / n;
                    x[k] = (float) (x[k] + kk * bpScratch[(size_t) (ch * kChunk + k)]);
                }
            }
            continue;
        }

        if (mode == 0 && ! rampingFromOn)
        {
            // keep the state quiet so re-enabling starts clean
            for (int ch = 0; ch < numCh; ++ch)
                state[(size_t) ch][(size_t) i] = {};
            continue;
        }

        for (int ch = 0; ch < numCh; ++ch)
        {
            auto* x = buffer.getWritePointer (ch, start);
            auto& st = state[(size_t) ch][(size_t) i];
            double z1 = st.z1, z2 = st.z2;
            for (int k = 0; k < n; ++k)
            {
                const double in = x[k];
                const double y = c.b0 * in + z1;
                z1 = c.b1 * in - c.a1 * y + z2;
                z2 = c.b2 * in - c.a2 * y;
                x[k] = (float) y;
            }
            st.z1 = z1;
            st.z2 = z2;
        }
    }
}
} // namespace mm
