// Windows named shared memory for the registry (lets Send and Main instances
// talk even when the DAW runs plugins in separate processes).
// Kept free of JUCE headers so <windows.h> can't clash with anything.
#include <cstddef>

#if defined (_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#endif

namespace maskmap
{
    void* openSharedBridgeMemory (size_t bytes)
    {
       #if defined (_WIN32)
        // "Local\" = shared by all processes of the current Windows login.
        HANDLE mapping = CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                             0, (DWORD) bytes, L"Local\\MaskMap_Bridge_v1");
        if (mapping == nullptr)
            return nullptr;

        void* view = MapViewOfFile (mapping, FILE_MAP_ALL_ACCESS, 0, 0, bytes);
        if (view == nullptr)
        {
            CloseHandle (mapping);
            return nullptr;
        }
        // The mapping handle is intentionally kept open for the life of the
        // process, so the memory stays valid while any instance exists.
        return view;
       #else
        (void) bytes;
        return nullptr; // other platforms: in-process registry only
       #endif
    }
}
