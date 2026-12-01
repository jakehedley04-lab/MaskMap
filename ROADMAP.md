# MaskMap roadmap

Milestones are built one at a time, in this order. Each one is tested in a DAW
before the next starts.

| #   | Milestone | Status |
|-----|-----------|--------|
| 1   | Project set-up, Main/Send switch, untouched pass-through, state saving | Done |
| 2   | Reference Check: reference loading, reference analysis, live mix analysis, loudness matching, overlay graph | |
| 3   | Reference Check: severity levels and plain-English tonal verdicts | |
| 4   | Send mode and track linking (registry), one-Main rule, track names in the Main | |
| 4b  | **"Balance volumes" button** (details below) | |
| 5   | MaskMap tab: clash detection and heatmap | |
| 6   | MaskMap tab: balance view and read-only fix plan | |
| 7   | Reference Check: track-level verdicts using Send data | |
| 8   | Built-in fix EQ on each Send | |
| 9   | "Apply recommended fixes" with gradual matching | |
| 10  | Dynamic EQ (cross-track ducking) | |
| 11  | Section markers, Eco mode, CPU/memory profiling, high-DPI checks, shared-memory fallback | |

---

## Milestone 4b — "Balance volumes"

A second button in Main mode, next to "Apply recommended fixes". Instead of
changing any EQ, it changes **only each track's volume** so the overall mix's
tonal balance gets as close to the reference as volume alone can get it.

### What it can and can't do
- It can fix balance problems caused by a track being too loud or too quiet
  overall (e.g. the bass track is too loud, so the low end is heavy).
- It can't fix a problem *inside* one track (e.g. a piano that is muddy but
  otherwise at the right level). That needs EQ, which is the job of
  "Apply recommended fixes" (Milestone 9).
- A reference is a finished stereo mix, so MaskMap can't read your reference
  artist's actual fader levels. It finds the track volumes that make your
  mix's frequency balance closest to the reference's.

### Volume control on each Send
- Each Send gets a simple volume trim, off (0 dB) by default. At 0 dB the
  audio is bit-identical to the input.
- Changes glide over about 1 second, so they never click.
- The trim is saved in the Send's own state, so the session sounds the same
  when reopened, even without the Main loaded.
- Your DAW faders still work as normal on top of it. (Put the Send last on the
  track's plugin chain.)
- Not exposed as DAW automation. The existing global "Fixes on/off" parameter
  also switches the volume trims on and off.

### How a round works (gradual, while the song plays)
1. Measure the real mix on the master bus, and each track's share of each
   frequency band (from the Send data, with each track's current trim applied).
2. Work out which set of track volumes would bring the 7 summary bands
   (Sub, Low, Low-mid, Mid, High-mid, Presence, Air) closest to the reference.
   Both are loudness-matched first, so only the balance counts, not how loud
   the whole mix is. The average change across tracks is kept near 0 dB, so it
   rebalances rather than just turning everything up or down.
3. Move each track a small step towards its target: no more than **0.5 dB per
   round**.
4. Wait for the change to settle and fresh analysis to arrive, then repeat.
   One round about every 4 seconds of playback (8 seconds in Eco mode).
   Pauses when the transport stops; carries on when you press play.

### Limits
- Total change per track: no more than **−6 dB** or **+3 dB** (turning down is
  preferred over turning up).
- Tracks that contribute under about 5% to every problem band are left alone.
- Vocals and lead instruments (detected from the track name) only get small
  changes (no more than ±1.5 dB in total), so a frequency match never buries
  the vocal.

### When it stops
- **Matched:** all 7 bands within ±1.5 dB of the reference.
- **Best it can do with volume:** the "How close" score hasn't improved for 3
  rounds. The message says what's left and suggests "Apply recommended fixes"
  for it, e.g. "Volumes are balanced as well as they can be. The remaining mud
  around 300 Hz is inside the Piano itself, so it needs EQ."
- **Limits reached**, **30 rounds**, or you press **Stop**.

### While running and afterwards
- The button changes to "Stop", with a progress bar, a "How close" score
  (e.g. "Match: 58% → 84%") and the round number.
- Each Send window shows its volume change (e.g. "Volume: −2.0 dB").
- Afterwards: **Undo volumes** (glides every track back to 0 dB), **Back one
  round**, a loudness-matched **Before / After** toggle, and a short summary,
  e.g. "9 rounds. Turned the Bass down 2.5 dB and the Pad down 1.5 dB, and the
  Vocal up 1 dB. Your mix now matches the reference in 6 of 7 bands."
- Greyed out with a plain reason when there's no reference loaded, no Sends
  connected, or MaskMap hasn't heard enough of the song yet.

### Working together with "Apply recommended fixes"
- The two buttons share the same round system, "How close" score and limits.
- Recommended order: balance volumes first, then apply EQ fixes for what's
  left. The EQ matching (Milestone 9) treats the volume trims as already set.

### Tests
- A mix where one Send ("Bass", low-band noise) is 6 dB too loud against a
  flat reference must end with the Bass turned down by about 6 dB (within
  1 dB), and all 7 bands balanced.
- No round moves any track more than 0.5 dB; totals never pass −6 / +3 dB.
- A track named "Vocal" never moves more than ±1.5 dB in total.
- "Undo volumes" returns every Send to bit-identical pass-through.
- "Back one round" restores exactly the previous round's volumes.
- No clicks when volumes change during playback.
- Stops with the right message on each stop condition; pauses when the
  transport stops.
