#include "ReferenceLoader.h"

namespace mm
{
ReferenceLoader::ReferenceLoader() : juce::Thread ("MaskMap reference loader") {}

ReferenceLoader::~ReferenceLoader()
{
    stopThread (5000);
}

void ReferenceLoader::start (const juce::File& f)
{
    if (busy.load())
        return;
    stopThread (1000);
    file = f;
    {
        const juce::ScopedLock sl (lock);
        currentName = f.getFileNameWithoutExtension();
    }
    progress = 0.0;
    busy = true;
    startThread (juce::Thread::Priority::low);
}

juce::String ReferenceLoader::getCurrentName() const
{
    const juce::ScopedLock sl (lock);
    return currentName;
}

bool ReferenceLoader::takeResult (Result& out)
{
    if (! hasResult.exchange (false))
        return false;
    const juce::ScopedLock sl (lock);
    out = result;
    return true;
}

void ReferenceLoader::run()
{
    auto r = analyseFile (file, [this] (double p)
    {
        progress = p;
        return ! threadShouldExit();
    });
    {
        const juce::ScopedLock sl (lock);
        result = r;
    }
    hasResult = true;
    busy = false;
}

ReferenceLoader::Result ReferenceLoader::analyseFile (const juce::File& f, std::function<bool (double)> cb)
{
    Result r;
    r.name = f.getFileNameWithoutExtension();
    juce::AudioFormatManager fm;
    fm.registerBasicFormats(); // WAV, AIFF, FLAC, Ogg, MP3 (when enabled), CoreAudio on mac
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (f));
    if (reader == nullptr)
    {
        r.error = "Couldn't read " + f.getFileName() + ". Use a WAV, AIFF, FLAC or MP3 file.";
        return r;
    }
    const int numCh = juce::jlimit (1, 2, (int) reader->numChannels);
    const double sr = reader->sampleRate > 0 ? reader->sampleRate : 44100.0;
    MixAnalyser analyser;
    analyser.prepare (sr, numCh);

    const int chunk = 1 << 15;
    juce::AudioBuffer<float> buf (numCh, chunk);
    const juce::int64 total = reader->lengthInSamples;
    for (juce::int64 pos = 0; pos < total; pos += chunk)
    {
        const int n = (int) juce::jmin ((juce::int64) chunk, total - pos);
        reader->read (&buf, 0, n, pos, true, numCh > 1);
        analyser.process (buf.getArrayOfReadPointers(), numCh, n, (double) pos / sr);
        if (cb && ! cb ((double) (pos + n) / (double) juce::jmax ((juce::int64) 1, total)))
        {
            r.error = "Cancelled";
            return r;
        }
    }

    r.curve = computeCurve (analyser.frames, analyser.blocks);
    if (! r.curve.valid)
    {
        r.error = f.getFileName() + " seems to be silent.";
        return r;
    }
    r.ok = true;
    return r;
}

ReferenceLoader::Result ReferenceLoader::analyseBuffer (const juce::AudioBuffer<float>& buffer, double sr, const juce::String& name)
{
    Result r;
    r.name = name;
    MixAnalyser analyser;
    analyser.prepare (sr, buffer.getNumChannels());
    const int chunk = 8192;
    for (int pos = 0; pos < buffer.getNumSamples(); pos += chunk)
    {
        const int n = juce::jmin (chunk, buffer.getNumSamples() - pos);
        std::array<const float*, 2> ptrs { buffer.getReadPointer (0, pos), buffer.getReadPointer (juce::jmin (1, buffer.getNumChannels() - 1), pos) };
        analyser.process (ptrs.data(), buffer.getNumChannels(), n, (double) pos / sr);
    }
    r.curve = computeCurve (analyser.frames, analyser.blocks);
    r.ok = r.curve.valid;
    return r;
}
} // namespace mm
