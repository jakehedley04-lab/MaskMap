# MaskMap

One VST3/AU plugin with two modes:

- **Main (master bus)**: compares your mix with a reference track in plain English ("Reference Check" tab) and shows which tracks fight in which frequency ranges, and when ("MaskMap" tab). It never changes the master audio.
- **Send (track)**: goes on each track, streams its analysis to the Main, and holds a corrective EQ that stays flat and fully bypassed until you apply a fix (with **Recommended** in the Main, or by hand).

New instances start in Send mode. Use the switch at the top of the window to pick the mode.

Screenshots, rendered from the test suite with synthetic tracks: `docs/main_reference_check.png`, `docs/main_maskmap.png` and `docs/send_eq.png`.

## Building

Requires CMake 3.22+ and a C++17 compiler. JUCE 8 is used from `external/JUCE` if present, otherwise CMake fetches JUCE 8.0.10.

```bash
git clone --depth 1 --branch 8.0.10 https://github.com/juce-framework/JUCE.git external/JUCE
```

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
```

```bash
cmake --build build --config Release --target MaskMap_VST3
```

- macOS: builds a universal (arm64 + x86_64) VST3 and AU (`--target MaskMap_AU`). Copy them to `~/Library/Audio/Plug-Ins/VST3` and `~/Library/Audio/Plug-Ins/Components`.
- Windows (x64): use the Visual Studio generator (`cmake -B build -A x64`). Copy `MaskMap.vst3` to `C:\Program Files\Common Files\VST3`.
- Linux: builds a VST3 (useful for testing).

The plugin ends up in `build/MaskMap_artefacts/Release/VST3/`.

## Using it

1. Put MaskMap on your master bus and switch it to **Main**. Only one Main can be active per session. If you try to make a second one, MaskMap asks whether to keep it as a Send or hand the Main role over.
2. Put MaskMap on your tracks (left in **Send** mode). Track names and colours come from the DAW when it provides them; otherwise type a name in the Send window. MaskMap uses the name to guess the instrument (kick, bass, vocal, guitar, piano, pad, and so on), which shapes the wording of the advice.
3. **Reference Check**: drop up to 3 reference files (WAV/AIFF/FLAC/MP3) onto the tab. With more than one, MaskMap averages them. Choose **Live** (rolling 10 s) or **Full song** (press Capture, play the song, press Stop). You can drop section markers ("Verse", "Chorus"). Without markers, a capture is split automatically wherever the loudness changes a lot.
4. **MaskMap**: the heatmap has one lane per track. Glowing boxes are clashes; click one for details. The fix list is ranked by expected improvement. **Recommended** (per track, per fix, or **Apply all**) sends gentle EQ moves (at most ±6 dB, fairly wide) to the Send. **Pass-through** and **Bypass all** let you A/B, and **Undo** / **Undo all** reverse the last Recommended change.
5. In a Send window you can see and edit the EQ. Teal points came from Recommended; orange points are your own. Drag a point to change frequency and gain, scroll to change width, double-click to add or remove a band.

## How it works

| Area | Files |
|---|---|
| 1/3-octave bands, 7 summary bands, ear weighting | `Source/Core/Bands.*` |
| BS.1770 K-weighting, gated integrated LUFS, short-term | `Source/Core/Loudness.*` |
| FFT band analysis (4096-pt Hann, 50% overlap; scaled up at high sample rates) | `Source/Core/BandAnalyser.*` |
| LTAS curves, silent-frame skipping, loudness normalisation | `Source/Core/MixAnalyser.*` |
| Collision detection, clash regions, energy shares | `Source/Core/Collision.*` |
| Instrument guessing from names/spectrum | `Source/Core/Instruments.*` |
| Plain-English phrasing with rotation | `Source/Core/Phrases.*` |
| Shared scoring: fix list and verdicts, Recommended EQ planning | `Source/Core/FixEngine.*` |
| EQ designs (RBJ biquads), zero-latency EQ engine | `Source/Eq/*` |
| In-process two-way registry (frames, EQ commands, Main ownership) | `Source/Comms/Registry.*` |
| Cross-process fallback (heartbeat + memory-mapped frames) | `Source/Comms/SharedMemoryBridge.*` |
| Main-mode analysis thread, history, snapshots, tick-off memory | `Source/Main/MainEngine.*` |
| Offline reference analysis | `Source/Main/ReferenceLoader.*` |
| Processor (modes, state, parameters) and UI | `Source/Plugin/*`, `Source/UI/*` |

### Real-time safety

- The audio thread never allocates, locks or does file I/O. A test counts allocations on the audio thread during processing, parameter changes and mode switches, and expects zero.
- Sends push mono post-EQ audio and timeline markers into lock-free FIFOs. One shared registry worker thread turns them into 31-band frames at 20 fps (stamped with host time) and computes EQ coefficients. Coefficients reach the audio thread through a lock-free triple buffer. In offline (non-realtime) renders they are recomputed inline, which is allocation-free, so automation stays accurate.
- Main pushes the master-bus audio into its own FIFO. Its analysis thread exists only in Main mode.
- Mode switches run on the message thread. The audio thread sees the change through atomics, and teardown waits until the audio thread has left the object, so audio is never suspended.
- The EQ ramps coefficient changes over 20 ms and crossfades pass-through and flat↔active over 20 ms. When the EQ is flat or in pass-through, the buffer isn't touched at all, so the output is bit-identical to the input.

### Parameters (automatable, saved with the session)

For each of the 8 bands: On, Type (Bell, Low shelf, High shelf, Low cut, High cut, Dynamic bell), Frequency, Gain, Width (Q) and Dynamic threshold. There's also one Pass-through parameter. The rest is saved in the plugin state: mode, track name, which bands came from Recommended, dynamic side-chain trigger tracks, undo snapshot, reference curves (not the audio), markers, Live/Full song and Bypass all.

## Tests

```bash
cmake --build build --target MaskMapTests
```

```bash
./build/MaskMapTests_artefacts/Release/MaskMapTests
```

283 checks cover:
- Band grouping, BS.1770 loudness and severity thresholds, all with test signals.
- The +8 dB low shelf giving "way too low-heavy", and frequency-only verdicts plus the hint when no Sends are connected.
- A collision found in the right band, a Kick/Bass clash verdict, and "buried by the Chords".
- Recommended fixing the Kick/Bass clash and ticking the fix off, and Recommended moving the low band back towards balanced.
- The ±6 dB cap, undo, the hand-edit prompt condition, and Bypass all / pass-through sync.
- One-Main rules, hand-over, "No Main found", and switching modes during playback (bit-identical output, zero audio-thread allocations).
- EQ response within 0.5 dB for every band type, zero latency, no clicks, and state save/restore.

Pass a category to run a subset: `core`, `eq`, `plugin`, `bench` (CPU numbers), or `screenshots` (set `MASKMAP_SCREENSHOT_DIR`).

pluginval (strictness 10), once per configuration. The `MASKMAP_VALIDATE_MODE` environment variable puts new instances in Main mode, or in Send mode with an EQ applied:

```bash
pluginval --strictness-level 10 --validate-in-process build/MaskMap_artefacts/Release/VST3/MaskMap.vst3
```

```bash
MASKMAP_VALIDATE_MODE=main pluginval --strictness-level 10 --validate-in-process build/MaskMap_artefacts/Release/VST3/MaskMap.vst3
```

```bash
MASKMAP_VALIDATE_MODE=send-eq pluginval --strictness-level 10 --validate-in-process build/MaskMap_artefacts/Release/VST3/MaskMap.vst3
```

## Status and known limitations

- **Platforms:** built and validated on Linux only (unit tests, plus pluginval in all three configurations). The CMake setup targets macOS universal VST3/AU and Windows x64, but those builds and real-DAW sessions haven't been tested yet.
- **Separate processes:** when a DAW runs plugins in separate processes, a Send shows "Not connected". It still publishes its analysis through a memory-mapped file, and the Main shows it for analysis only. EQ fixes can't be sent back across processes yet, so Recommended is greyed out for those tracks. Detection relies on heartbeat files in the temp folder, so two DAWs open at the same time can confuse it.
- **Dynamic side-chain bands:** these follow the trigger track's low-band (<150 Hz) or full-band level, not the exact band being cut.
- **Recommended caps:** fixes stay within ±6 dB. Two tracks at exactly the same level and range can therefore only be pulled about 6 dB apart, which reduces the clash a lot but may not remove it completely.
- **CPU (2.1 GHz Xeon, 48 kHz, `bench` test):**
  - Send, EQ flat: about 0.02% on the audio thread plus 0.15% background analysis.
  - Send with 4 bands: about 0.33% in total.
  - Main: about 0.4% analysis plus 0.7% for verdicts with one Send.
  - Verdict cost grows with the number of tracks and the length of a capture.
