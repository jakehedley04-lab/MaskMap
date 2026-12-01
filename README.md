# MaskMap

A mixing assistant plugin for Windows (VST3). It listens to your mix, compares
it with reference tracks, finds tracks that are covering each other up, and
tells you in plain English what's wrong and which track is causing it. Then,
if you want, it fixes it gradually: tiny EQ or volume changes on your tracks,
round by round while the song plays. Your audio is untouched until you press a
button.

---

## Getting the plugin (no programming tools needed)

MaskMap is built automatically by GitHub every time the code changes.

1. Open this project on GitHub and click the **Actions** tab.
2. Click the newest run of **"Build MaskMap (Windows VST3)"**.
3. Scroll down to **Artifacts** and click **MaskMap-VST3-Windows-x64**. A zip file downloads.
4. Unzip it. Inside is a folder called **MaskMap.vst3**.

## Installing

1. Close your DAW.
2. Copy the whole **MaskMap.vst3** folder into `C:\Program Files\Common Files\VST3`
   (Windows asks for permission: click Continue). Replace the old one if it's there.
3. Open your DAW and rescan plugins.

## Using it

**1. Set it up**
- Put MaskMap on your **master bus** and click **Main (master bus)** at the top. Only one Main per session.
- Put MaskMap on each **track** and leave it on **Send (track)** (the default). Put it **last** in each track's plugin chain.
- Each Send window should say **Connected to Main**.

**2. Load a reference** (Reference Check tab)
- Drag a WAV, AIFF, FLAC or MP3 onto the tab, or click **Load...**. Up to 3; they're averaged.
- Only the reference's frequency curve is kept, not the audio.

**3. Let it listen**
- **Live**: press play; results cover the last 10 seconds.
- **Full song**: press **Capture**, play the song through, press **Stop capture**. Results cover the whole song.
- **Sections...**: add markers (Intro, Verse, Chorus...) at the playhead, or press **Suggest sections** after a capture. Then pick a section in the drop-down to see results for just that part.

**4. Read the verdicts**
- Reference Check lists what's wrong, worst first, naming the tracks responsible.
- **Show in MaskMap** jumps to that clash on the heatmap. In the MaskMap tab, hot colours = tracks covering each other; click one for details. The right side shows the balance per band and the **fix plan** (what the button will do).
- Hover over the graphs to see which tracks make up each band.

**5. Fix it (optional)**
- Press play, then **Apply recommended fixes** (EQ) or **Balance volumes** (volume only).
- Every few seconds of playback MaskMap makes one small round of changes (never more than 0.5 dB per band per round). Watch the **Matching** panel: bars walk into the green "balanced" zone, the score climbs, and the round log says what changed. It pauses when you stop playback.
- It stops by itself and tells you why. You can also press **Stop**.
- **Before / After** compares at the same loudness. **Back one round** undoes the last step. **Undo fixes** / **Undo volumes** glides everything back to untouched.
- Fixes are saved with each track, so the session sounds the same when you reopen it.

**Settings** (Main window): **Eco mode** (on by default) uses less CPU and updates a bit slower. **Include optional fixes** also works on small problems.

## Limits MaskMap keeps to
- No more than 0.5 dB change per band per round, −6 dB cut or +3 dB boost per EQ band in total, max 8 EQ bands per track.
- Vocals and leads only get small changes (±1.5 dB).
- It never dulls the mix to match: no treble shelves, top-end cuts are limited and only on the track causing harshness, and a round that would make the mix duller or bury the vocal is skipped.
- The master bus is never EQ'd. All changes happen on the tracks.

## Known limitations
- **Ducking (dynamic EQ) can be up to one audio buffer late**, because tracks may be processed in any order. A fast attack and smooth release make this inaudible in practice.
- **Plugins and faders after the Send aren't heard by it.** Put the Send last on the track. MaskMap measures the real master bus every round, so it stays on target, but its "who's responsible" shares are approximate if you change faders a lot.
- **FX returns and buses without a Send** show up on the master but can't be blamed on (or fixed on) a track.
- **Two DAWs open at the same time** would see each other's MaskMaps (instances find each other through Windows shared memory, which is what lets them work in DAWs that run plugins in separate processes).
- **Track names and colours** come from your DAW; not every DAW shares them. Double-click the name in a Send window to type one.
- If your DAW doesn't report whether it's playing, MaskMap assumes it is whenever there's sound.

## Design notes (where it differs from the original brief, and why)
- **Comparing with the reference:** both are loudness-normalised, then lined up where most of the spectrum agrees. Without that second step, one heavy band (say +8 dB of bass) made every other band look too quiet and produced false "dull" and "scooped" verdicts.
- **Track analysis uses a 4096-point FFT** (not 2048). With no overlap it costs about the same, and a 2048-point FFT can't separate the bands below about 100 Hz.
- **EQ glides:** settings are prepared off the audio thread; during a glide the filter maths is refreshed every 32 samples on the audio thread (cheap, no memory allocation), then stops.
- **"−6 dB per band":** applies to each EQ band. When a region's first cut reaches −6 dB and it's still too loud, MaskMap may add a second cut elsewhere in that region, or nudge the other tracks up slightly (max +1.5 dB) instead.
- **Before/After loudness matching** uses a temporary level trim on the tracks during "Before" only.
- **Eco mode's heatmap length** (10 vs 15 minutes) takes effect the next time an instance becomes the Main.

## Building it yourself (optional)

You need Visual Studio 2022 or newer ("Desktop development with C++") and CMake. JUCE is downloaded automatically.

```
cmake -S . -B build -A x64
cmake --build build --config Release
```

The plugin ends up in `build\output\MaskMap.vst3`; the tests are `build\MaskMapTests_artefacts\Release\MaskMapTests.exe`.
For the hidden CPU readout, configure with `-DMASKMAP_DEBUG_READOUT=ON` (never in release builds).
