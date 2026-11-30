#pragma once

#include "Registry.h"

namespace mm
{
/** Cross-process fallback for DAWs that run plugins in separate processes (sandboxing).

    - The Main writes a heartbeat file every second. A Send that can't find an in-process
      Main but sees a fresh heartbeat from another process knows the Main exists but is
      unreachable through the in-process registry -> "Not connected".
    - In that case the Send also publishes its latest analysis frame through a small
      memory-mapped file (seqlock protected). The Main reads these and shows the track for
      analysis only (EQ fixes can't be sent back across processes yet, so it is listed as
      "Not connected" and its Recommended button is greyed out). */
namespace ipc
{
juce::File directory();
int currentPid();

void writeMainHeartbeat();
void removeMainHeartbeat();
/** True if a Main heartbeat newer than 3 s exists from a different process. */
bool foreignMainAlive();

struct RemoteRecord
{
    juce::uint32 magic;
    juce::uint32 version;
    volatile juce::uint32 seq;
    juce::uint32 colour;
    double wallMs;
    double time;
    juce::uint32 frameCounter;
    juce::uint32 timeFromHost;
    char persistentId[64];
    char name[96];
    float db[kNumBands];
};

class RemoteSendWriter
{
public:
    ~RemoteSendWriter();
    bool open (const juce::String& persistentId);
    void close();
    bool isOpen() const { return mapped != nullptr; }
    void write (const SendIdentity& identity, const TrackFrame& frame);

private:
    juce::File file;
    std::unique_ptr<juce::MemoryMappedFile> mapped;
    juce::uint32 counter = 0;
};

struct RemoteTrack
{
    juce::String persistentId, name;
    juce::Colour colour;
    TrackFrame frame;
    juce::uint32 frameCounter = 0;
};

class RemoteSendReader
{
public:
    /** Re-scans the directory (call ~once a second). */
    void rescan();
    /** Reads the current record of every remote Send. */
    std::vector<RemoteTrack> read();

private:
    struct Entry
    {
        juce::File file;
        std::unique_ptr<juce::MemoryMappedFile> mapped;
    };
    std::vector<Entry> entries;
};
} // namespace ipc
} // namespace mm
