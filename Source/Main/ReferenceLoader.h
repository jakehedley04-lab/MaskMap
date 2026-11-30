#pragma once

#include "../Core/MixAnalyser.h"
#include <juce_audio_formats/juce_audio_formats.h>

namespace mm
{
/** Analyses a reference file (WAV/AIFF/FLAC/MP3) on a background thread.
    Poll getProgress() / takeResult() from the message thread. */
class ReferenceLoader : private juce::Thread
{
public:
    ReferenceLoader();
    ~ReferenceLoader() override;

    void start (const juce::File& file);
    bool isBusy() const { return busy.load(); }
    double getProgress() const { return progress.load(); }
    juce::String getCurrentName() const;

    struct Result
    {
        bool ok = false;
        juce::String name, error;
        Curve curve;
    };
    /** Returns true (once) when a finished result is available. */
    bool takeResult (Result& out);

    /** Synchronous analysis (also used by tests). */
    static Result analyseFile (const juce::File& file, std::function<bool (double)> progressCallback = {});
    static Result analyseBuffer (const juce::AudioBuffer<float>& buffer, double sampleRate, const juce::String& name);

private:
    void run() override;

    juce::File file;
    std::atomic<bool> busy { false }, hasResult { false };
    std::atomic<double> progress { 0.0 };
    mutable juce::CriticalSection lock;
    Result result;
    juce::String currentName;
};
} // namespace mm
