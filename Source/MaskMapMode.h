#pragma once

// The two jobs a MaskMap instance can do.
namespace maskmap
{
    enum class Mode : int
    {
        Send = 0, // on a track: streams its data to the Main, applies its own fixes
        Main = 1  // on the master bus: receives everything, shows the full UI
    };

    inline const char* modeToString (Mode m) { return m == Mode::Main ? "main" : "send"; }

    inline Mode modeFromString (const juce::String& s)
    {
        return s.equalsIgnoreCase ("main") ? Mode::Main : Mode::Send;
    }
}
