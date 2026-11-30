#include "TestHelpers.h"
#include "Eq/EqDesign.h"
#include <cstdlib>
#include <new>

// ---------------------------------------------------------------- allocation counting
static thread_local bool tlCount = false;
static std::atomic<int> gAllocs { 0 };

void* operator new (std::size_t n)
{
    if (tlCount)
        ++gAllocs;
    if (void* p = std::malloc (n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void* operator new[] (std::size_t n)
{
    if (tlCount)
        ++gAllocs;
    if (void* p = std::malloc (n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void* operator new (std::size_t n, const std::nothrow_t&) noexcept
{
    if (tlCount)
        ++gAllocs;
    return std::malloc (n ? n : 1);
}
void* operator new[] (std::size_t n, const std::nothrow_t&) noexcept
{
    if (tlCount)
        ++gAllocs;
    return std::malloc (n ? n : 1);
}
void operator delete (void* p) noexcept { std::free (p); }
void operator delete[] (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept { std::free (p); }

namespace mmtest
{
void setCountAllocationsOnThisThread (bool b) { tlCount = b; }
int allocationCount() { return gAllocs.load(); }
void resetAllocationCount() { gAllocs = 0; }

juce::AudioBuffer<float> pinkNoise (double seconds, double sr, int channels, juce::uint32 seed, float gainDb)
{
    const int n = (int) (seconds * sr);
    juce::AudioBuffer<float> b (channels, n);
    juce::Random rng ((juce::int64) seed);
    const float g = juce::Decibels::decibelsToGain (gainDb);
    for (int c = 0; c < channels; ++c)
    {
        // Paul Kellett's refined pink filter
        double b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
        auto* d = b.getWritePointer (c);
        for (int i = 0; i < n; ++i)
        {
            const double w = rng.nextFloat() * 2.0 - 1.0;
            b0 = 0.99886 * b0 + w * 0.0555179;
            b1 = 0.99332 * b1 + w * 0.0750759;
            b2 = 0.96900 * b2 + w * 0.1538520;
            b3 = 0.86650 * b3 + w * 0.3104856;
            b4 = 0.55000 * b4 + w * 0.5329522;
            b5 = -0.7616 * b5 - w * 0.0168980;
            const double pink = b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362;
            b6 = w * 0.115926;
            d[i] = (float) (pink * 0.11) * g * 4.0f;
        }
    }
    return b;
}

static void runBiquad (juce::AudioBuffer<float>& b, const BiquadCoeffs& c)
{
    for (int ch = 0; ch < b.getNumChannels(); ++ch)
    {
        double z1 = 0, z2 = 0;
        auto* d = b.getWritePointer (ch);
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const double x = d[i];
            const double y = c.b0 * x + z1;
            z1 = c.b1 * x - c.a1 * y + z2;
            z2 = c.b2 * x - c.a2 * y;
            d[i] = (float) y;
        }
    }
}

void applyBand (juce::AudioBuffer<float>& b, const EqBand& band, double sr)
{
    runBiquad (b, designBand (band, sr));
}

void lowPass (juce::AudioBuffer<float>& b, double freq, double sr, int stages)
{
    EqBand lp;
    lp.on = true;
    lp.type = BandType::HighCut;
    lp.freq = (float) freq;
    lp.q = 0.707f;
    for (int i = 0; i < stages; ++i)
        applyBand (b, lp, sr);
}

juce::AudioBuffer<float> bandNoise (double lo, double hi, double seconds, double sr, int channels, juce::uint32 seed, float gainDb)
{
    const int n = (int) (seconds * sr);
    juce::AudioBuffer<float> b (channels, n);
    juce::Random rng ((juce::int64) seed);
    for (int c = 0; c < channels; ++c)
        for (int i = 0; i < n; ++i)
            b.setSample (c, i, rng.nextFloat() * 2.0f - 1.0f);
    EqBand hp;
    hp.on = true;
    hp.type = BandType::LowCut;
    hp.freq = (float) lo;
    hp.q = 0.707f;
    EqBand lp = hp;
    lp.type = BandType::HighCut;
    lp.freq = (float) hi;
    for (int k = 0; k < 4; ++k)
    {
        applyBand (b, hp, sr);
        applyBand (b, lp, sr);
    }
    // normalise to the requested RMS
    double ms = 0;
    for (int c = 0; c < channels; ++c)
        for (int i = 0; i < n; ++i)
            ms += (double) b.getSample (c, i) * b.getSample (c, i);
    ms /= (double) n * channels;
    const float g = juce::Decibels::decibelsToGain (gainDb) / (float) std::sqrt (juce::jmax (1.0e-20, ms));
    b.applyGain (g);
    return b;
}

juce::AudioBuffer<float> sine (double freq, double seconds, double sr, int channels, float amplitude)
{
    const int n = (int) (seconds * sr);
    juce::AudioBuffer<float> b (channels, n);
    for (int c = 0; c < channels; ++c)
        for (int i = 0; i < n; ++i)
            b.setSample (c, i, amplitude * (float) std::sin (2.0 * juce::MathConstants<double>::pi * freq * i / sr));
    return b;
}

void addInto (juce::AudioBuffer<float>& dest, const juce::AudioBuffer<float>& src)
{
    for (int c = 0; c < dest.getNumChannels(); ++c)
        dest.addFrom (c, 0, src, juce::jmin (c, src.getNumChannels() - 1), 0, juce::jmin (dest.getNumSamples(), src.getNumSamples()));
}

void process (MaskMapProcessor& p, juce::AudioBuffer<float>& audio, int blockSize)
{
    juce::MidiBuffer midi;
    for (int pos = 0; pos < audio.getNumSamples(); pos += blockSize)
    {
        const int n = juce::jmin (blockSize, audio.getNumSamples() - pos);
        juce::AudioBuffer<float> view (audio.getArrayOfWritePointers(), audio.getNumChannels(), pos, n);
        p.processBlock (view, midi);
    }
}

// ---------------------------------------------------------------- Session
Session::Session (double rate) : sr (rate) {}

Session::~Session()
{
    main.reset();
    sends.clear();
}

MaskMapProcessor& Session::addSend (const juce::String& name)
{
    auto p = std::make_unique<MaskMapProcessor>();
    p->setPlayConfigDetails (2, 2, sr, 1024);
    p->prepareToPlay (sr, 1024);
    p->setUserTrackName (name);
    sends.push_back (std::move (p));
    return *sends.back();
}

MaskMapProcessor& Session::makeMain()
{
    main = std::make_unique<MaskMapProcessor>();
    main->setPlayConfigDetails (2, 2, sr, 1024);
    main->prepareToPlay (sr, 1024);
    main->requestMode (MaskMapProcessor::Mode::Main);
    return *main;
}

void Session::pumpAll()
{
    for (auto& s : sends)
        s->pump();
    if (main)
        main->pump();
    Registry::getInstance()->runWorkerOnce();
}

void Session::play (const std::vector<juce::AudioBuffer<float>*>& perSend, int blockSize)
{
    int length = 0;
    for (auto* b : perSend)
        length = juce::jmax (length, b->getNumSamples());
    juce::MidiBuffer midi;
    juce::AudioBuffer<float> mixBlock (2, blockSize), sendBlock (2, blockSize);
    for (int pos = 0; pos < length; pos += blockSize)
    {
        const int n = juce::jmin (blockSize, length - pos);
        mixBlock.clear();
        for (size_t i = 0; i < sends.size() && i < perSend.size(); ++i)
        {
            juce::AudioBuffer<float> view (sendBlock.getArrayOfWritePointers(), 2, 0, n);
            for (int c = 0; c < 2; ++c)
                view.copyFrom (c, 0, *perSend[i], juce::jmin (c, perSend[i]->getNumChannels() - 1), pos, n);
            sends[i]->processBlock (view, midi);
            for (int c = 0; c < 2; ++c)
                mixBlock.addFrom (c, 0, view, c, 0, n);
        }
        if (main)
        {
            juce::AudioBuffer<float> view (mixBlock.getArrayOfWritePointers(), 2, 0, n);
            main->processBlock (view, midi);
        }
        // keep the FIFOs drained like the background threads would
        if ((pos / blockSize) % 8 == 7)
        {
            Registry::getInstance()->runWorkerOnce();
            if (main && main->getMainEngine())
                main->getMainEngine()->runOnce (false);
        }
    }
    Registry::getInstance()->runWorkerOnce();
    if (main && main->getMainEngine())
        main->getMainEngine()->runOnce (false);
}

std::shared_ptr<const Snapshot> Session::capture (const std::vector<juce::AudioBuffer<float>*>& perSend)
{
    auto* e = main->getMainEngine();
    main->setLiveMode (false);
    Registry::getInstance()->runWorkerOnce();
    e->runOnce (false);
    e->startCapture();
    e->runOnce (false);
    play (perSend);
    e->stopCapture();
    e->runOnce (true);
    return e->getSnapshot();
}

std::shared_ptr<const Snapshot> Session::refresh()
{
    pumpAll();
    main->getMainEngine()->runOnce (true);
    return main->getMainEngine()->getSnapshot();
}
} // namespace mmtest
