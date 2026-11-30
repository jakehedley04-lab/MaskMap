#pragma once

#include "Plugin/PluginProcessor.h"
#include <atomic>

namespace mmtest
{
using namespace mm;

/** Allocation counting (global operator new is replaced in TestHelpers.cpp). */
void setCountAllocationsOnThisThread (bool);
int allocationCount();
void resetAllocationCount();

juce::AudioBuffer<float> pinkNoise (double seconds, double sr, int channels, juce::uint32 seed, float gainDb = -20.0f);
juce::AudioBuffer<float> bandNoise (double lo, double hi, double seconds, double sr, int channels, juce::uint32 seed, float gainDb = -20.0f);
juce::AudioBuffer<float> sine (double freq, double seconds, double sr, int channels, float amplitude);
void applyBand (juce::AudioBuffer<float>& b, const EqBand& band, double sr);
void lowPass (juce::AudioBuffer<float>& b, double freq, double sr, int stages = 4);
void addInto (juce::AudioBuffer<float>& dest, const juce::AudioBuffer<float>& src);

/** Runs audio through a processor in blocks. */
void process (MaskMapProcessor& p, juce::AudioBuffer<float>& audio, int blockSize = 512);

/** A small "session": N Send instances (named) + one Main, each fed its own signal. */
struct Session
{
    explicit Session (double sampleRate = 48000.0);
    ~Session();
    MaskMapProcessor& addSend (const juce::String& name);
    MaskMapProcessor& makeMain();
    /** Feeds per-send buffers through each Send, sums them into the Main, pumps everything. */
    void play (const std::vector<juce::AudioBuffer<float>*>& perSend, int blockSize = 1024);
    /** Capture a passage in "Full song" mode and return the snapshot. */
    std::shared_ptr<const Snapshot> capture (const std::vector<juce::AudioBuffer<float>*>& perSend);
    void pumpAll();
    std::shared_ptr<const Snapshot> refresh();

    double sr;
    std::vector<std::unique_ptr<MaskMapProcessor>> sends;
    std::unique_ptr<MaskMapProcessor> main;
};
} // namespace mmtest
