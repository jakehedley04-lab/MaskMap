#include "SharedMemoryBridge.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#else
 #include <unistd.h>
#endif

namespace mm::ipc
{
static constexpr juce::uint32 kMagic = 0x4d4d4150; // "MMAP"
static constexpr juce::uint32 kVersion = 1;

juce::File directory()
{
    auto d = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("MaskMap-IPC");
    d.createDirectory();
    return d;
}

int currentPid()
{
   #if JUCE_WINDOWS
    return (int) GetCurrentProcessId();
   #else
    return (int) getpid();
   #endif
}

static juce::File heartbeatFile() { return directory().getChildFile ("main-" + juce::String (currentPid()) + ".hb"); }

void writeMainHeartbeat()
{
    heartbeatFile().replaceWithText (juce::String (juce::Time::currentTimeMillis()));
}

void removeMainHeartbeat()
{
    heartbeatFile().deleteFile();
}

bool foreignMainAlive()
{
    const auto now = juce::Time::getCurrentTime();
    for (auto& f : directory().findChildFiles (juce::File::findFiles, false, "main-*.hb"))
    {
        if (f == heartbeatFile())
            continue;
        if ((now - f.getLastModificationTime()).inSeconds() < 3.0)
            return true;
    }
    return false;
}

static void copyString (char* dest, size_t size, const juce::String& s)
{
    std::memset (dest, 0, size);
    s.copyToUTF8 (dest, size - 1);
}

RemoteSendWriter::~RemoteSendWriter() { close(); }

bool RemoteSendWriter::open (const juce::String& persistentId)
{
    close();
    file = directory().getChildFile ("send-" + juce::String (currentPid()) + "-" + juce::String::toHexString (persistentId.hashCode64()) + ".mmf");
    {
        juce::FileOutputStream os (file);
        if (! os.openedOk())
            return false;
        os.setPosition (0);
        os.truncate();
        juce::HeapBlock<char> zeros (sizeof (RemoteRecord), true);
        os.write (zeros.get(), sizeof (RemoteRecord));
    }
    mapped = std::make_unique<juce::MemoryMappedFile> (file, juce::MemoryMappedFile::readWrite, false);
    if (mapped->getData() == nullptr || mapped->getSize() < sizeof (RemoteRecord))
    {
        mapped.reset();
        return false;
    }
    auto* r = static_cast<RemoteRecord*> (mapped->getData());
    r->magic = kMagic;
    r->version = kVersion;
    return true;
}

void RemoteSendWriter::close()
{
    mapped.reset();
    if (file != juce::File())
        file.deleteFile();
    file = juce::File();
}

void RemoteSendWriter::write (const SendIdentity& id, const TrackFrame& frame)
{
    if (mapped == nullptr)
        return;
    auto* r = static_cast<RemoteRecord*> (mapped->getData());
    r->seq = r->seq + 1;
    std::atomic_thread_fence (std::memory_order_seq_cst);
    r->colour = id.colour.getARGB();
    r->wallMs = (double) juce::Time::currentTimeMillis();
    r->time = frame.time;
    r->timeFromHost = frame.timeFromHost ? 1u : 0u;
    r->frameCounter = ++counter;
    copyString (r->persistentId, sizeof (r->persistentId), id.persistentId);
    copyString (r->name, sizeof (r->name), id.name);
    for (int b = 0; b < kNumBands; ++b)
        r->db[b] = frame.db[(size_t) b];
    std::atomic_thread_fence (std::memory_order_seq_cst);
    r->seq = r->seq + 1;
}

void RemoteSendReader::rescan()
{
    const auto prefix = "send-" + juce::String (currentPid()) + "-";
    std::vector<Entry> next;
    for (auto& f : directory().findChildFiles (juce::File::findFiles, false, "send-*.mmf"))
    {
        if (f.getFileName().startsWith (prefix) || f.getSize() < (juce::int64) sizeof (RemoteRecord))
            continue;
        Entry e;
        e.file = f;
        for (auto& old : entries)
            if (old.file == f)
                e.mapped = std::move (old.mapped);
        if (e.mapped == nullptr)
            e.mapped = std::make_unique<juce::MemoryMappedFile> (f, juce::MemoryMappedFile::readOnly, false);
        if (e.mapped->getData() != nullptr)
            next.push_back (std::move (e));
    }
    entries = std::move (next);
}

std::vector<RemoteTrack> RemoteSendReader::read()
{
    std::vector<RemoteTrack> out;
    const double now = (double) juce::Time::currentTimeMillis();
    for (auto& e : entries)
    {
        const auto* r = static_cast<const RemoteRecord*> (e.mapped->getData());
        if (r->magic != kMagic || r->version != kVersion)
            continue;
        for (int attempt = 0; attempt < 4; ++attempt)
        {
            const auto s1 = r->seq;
            std::atomic_thread_fence (std::memory_order_seq_cst);
            RemoteRecord copy;
            std::memcpy (&copy, (const void*) r, sizeof (RemoteRecord));
            std::atomic_thread_fence (std::memory_order_seq_cst);
            const auto s2 = r->seq;
            if (s1 != s2 || (s1 & 1u) != 0)
                continue;
            if (now - copy.wallMs > 3000.0)
                break; // stale
            RemoteTrack t;
            copy.persistentId[sizeof (copy.persistentId) - 1] = 0;
            copy.name[sizeof (copy.name) - 1] = 0;
            t.persistentId = juce::String::fromUTF8 (copy.persistentId);
            t.name = juce::String::fromUTF8 (copy.name);
            t.colour = juce::Colour (copy.colour);
            t.frame.time = copy.time;
            t.frame.timeFromHost = copy.timeFromHost != 0;
            for (int b = 0; b < kNumBands; ++b)
                t.frame.db[(size_t) b] = copy.db[b];
            t.frameCounter = copy.frameCounter;
            out.push_back (t);
            break;
        }
    }
    return out;
}
} // namespace mm::ipc
