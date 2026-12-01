# MaskMap

A mixing assistant plugin (Windows, VST3). It listens to your mix, compares it
with reference tracks, finds tracks that are covering each other up, and tells
you in plain English what's wrong — and which track is causing it.

> **Status: Milestone 1 of 11.** The plugin loads, has the Main/Send switch,
> and passes audio through untouched. The analysis and fixes arrive in later
> milestones (see `ROADMAP.md` for the plan and `CHANGELOG.md` for what's done).

---

## Getting the plugin (no programming tools needed)

MaskMap is built automatically by GitHub every time the code changes.

1. Open this project on GitHub and click the **Actions** tab.
2. Click the newest run of **"Build MaskMap (Windows VST3)"** that has a green tick.
3. Scroll down to **Artifacts** and click **MaskMap-VST3-Windows-x64**. A zip file downloads.
4. Unzip it. Inside is a folder called **MaskMap.vst3**.

## Installing

1. Copy the whole **MaskMap.vst3** folder into
   `C:\Program Files\Common Files\VST3`
   (Windows will ask for permission — click Continue).
2. Open your DAW and rescan plugins (or restart it).
3. MaskMap appears under the maker name "MaskMap".

To update, close your DAW, delete the old `MaskMap.vst3` folder there, and copy in the new one.

## Using it (current milestone)

- Put MaskMap on your **master bus** and click **Main (master bus)** at the top.
- Put MaskMap on each **track** and leave it on **Send (track)** (the default).
- **Tip:** put the Send as the **last plugin** on each track, so it hears the track the way it really ends up.

## Building it yourself (optional)

You need Visual Studio 2022 (with "Desktop development with C++") and CMake.
JUCE is downloaded automatically.

```
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

The finished plugin is in `build\output\MaskMap.vst3`.
The tests are `build\MaskMapTests_artefacts\Release\MaskMapTests.exe`.

## Known limitations

- **Cross-track ducking can be up to one audio buffer late** (once the dynamic EQ arrives in milestone 10). Fast attack and smooth release make this inaudible in practice.
- **Sends need the DAW to run plugins in the same process** until the shared-memory fallback (milestone 11). Some DAWs (for example Bitwig with plugin sandboxing on) run plugins separately.
- **Track names and colours** come from the DAW. Not every DAW shares them; if yours doesn't, double-click the name in a Send window to type one.
