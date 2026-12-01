# Changelog

## Milestones 2-11 and 4b: the whole plugin
- **Reference Check:** load up to 3 references (WAV/AIFF/FLAC/MP3, drag-and-drop or browse), analysed in the background with a progress bar; only the curve is saved. Live (last 10 s) and Full song (Capture) analysis, loudness-normalised comparison, overlay graph, 7-band balance bars, hover to see which tracks make up a band.
- **Plain-English verdicts** with varied phrasing, worst first: tonal problems with culprit tracks, clashes named by instrument ("The Vocal is getting buried by the Chords"), masked vs simply too quiet, "Show in MaskMap" links, no-Sends hint, "Fixed" items after a new capture.
- **Sections:** markers at the playhead, suggested sections from loudness changes, results per section.
- **Send mode + registry:** tracks stream their band levels to the Main; one-Main rule with a hand-over dialog; works across sandboxed plugin processes via Windows shared memory.
- **MaskMap tab:** clash detection, heatmap (one lane per track, time across, clashes in hot colours, click for details, zoom, follow playback), balance view, read-only fix plan with optional items.
- **Fix EQ on each Send:** up to 8 bands (bell, shelves, low cut, dynamic bell), zero latency, smooth glides, bit-identical when idle, saved with the track.
- **Apply recommended fixes:** gradual matching in rounds while playing, max 0.5 dB per band per round, shared across tracks by contribution, protected vocals/leads, never dulls the mix, live Matching panel (band bars, score chart, changed tracks with EQ curves, round log), stop reasons, Stop, Undo, Back one round, loudness-matched Before/After, summary pop-up.
- **Balance volumes (4b):** the same rounds, but only track volumes change.
- **Dynamic EQ:** ducks a track only while another plays in that range.
- **Eco mode**, hidden CPU readout (build flag), shared background thread, no drawing when windows are closed, nothing analysed when stopped or silent.
- **Tests:** maths, loudness, verdicts, clashes, gradual matching, limits, Back one round, Undo, clicks, dynamic EQ, Balance volumes, mode switching, state, 40-track load test, Eco mode, windows. pluginval at strictness 10 in Send, Main and with-fixes setups.

## Milestone 1: project set-up and the Main/Send switch
- Windows VST3 project, Main/Send switch, untouched pass-through, state saving, GitHub Actions build.
