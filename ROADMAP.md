# MaskMap roadmap

All milestones are built. See CHANGELOG.md for what each added and README.md for how to use it.

| #   | Milestone | Status |
|-----|-----------|--------|
| 1   | Project set-up, Main/Send switch, untouched pass-through, state saving | Done |
| 2   | Reference Check: reference loading, reference analysis, live mix analysis, loudness matching, overlay graph | Done |
| 3   | Reference Check: severity levels and plain-English tonal verdicts | Done |
| 4   | Send mode and track linking (registry), one-Main rule, track names in the Main | Done |
| 4b  | **"Balance volumes" button** (details below) | Done |
| 5   | MaskMap tab: clash detection and heatmap | Done |
| 6   | MaskMap tab: balance view and read-only fix plan | Done |
| 7   | Reference Check: track-level verdicts using Send data | Done |
| 8   | Built-in fix EQ on each Send | Done |
| 9   | "Apply recommended fixes" with gradual matching, a live progress view, and protection against muffling (details below) | Done |
| 10  | Dynamic EQ (cross-track ducking) | Done |
| 11  | Section markers, Eco mode, CPU/memory profiling, high-DPI checks, shared-memory fallback | Done |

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

### Visual and muffling protection
- Uses the same live progress view as Milestone 9 (see below), showing the
  volume change per track instead of EQ curves.
- The same "no muffling" rules apply: it won't turn down every bright track
  just to dull the top end to match a darker reference.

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

---

## Milestone 9 additions — see it working, and never muffle the mix

Feedback on the earlier version: "I can't really tell if it's doing anything"
and "don't just muffle the mix to fit the reference". Its main cause of
muffling was wide high-frequency cuts on several tracks at once whenever the
top end measured brighter than the reference. The rules below replace that.

### 1. A live "Matching" view (appears while matching runs, and stays after)
A panel in the Main window, visible from both tabs, redrawn **once per round**
(no animation, so it stays light on CPU):

- **Band bars:** the 7 bands (Sub to Air). Each one shows a hollow marker for
  where it **started**, a solid bar for where it is **now**, and a shaded
  "balanced" zone (±1.5 dB). You can see each bar walk into the zone round by
  round. Bands that are done get a tick.
- **Match score line:** a small line chart with one point per round
  (e.g. 58% → 63% → 71% → …), so you can see whether it's improving or has
  levelled off.
- **Curves:** the Reference Check graph shows three lines: the reference, your
  mix **before** matching started, and your mix **now**.
- **Track list:** one row per track that's being changed, with its colour, a
  small EQ curve of its total changes so far, and a plain summary
  (e.g. "Piano: −2.0 dB at 300 Hz, wide"). Tracks changed in the latest round
  are highlighted.
- **Round log:** one line per round, newest first, e.g.
  "Round 6: trimmed Piano and Pad at 300 Hz (−0.5 dB each). Low-mid now
  +2.1 dB (was +4.8 dB)."
- **Status line:** "Round 7 of up to 30 · next round in 3 s" (text updated once
  per second), or "Paused — press play" when the transport is stopped.
- **Hear it:** the Before / After toggle sits right in this panel.
  Changes of 0.5 dB per round are meant to be subtle; Before / After lets you
  hear the total so far at the same loudness.

### 2. No muffling: protection rules
- **Fix the cause, not the top end.** When the high end measures too bright
  compared with the reference, first check whether the lows or low-mids are
  simply too light, and correct those instead. A mix that is "too bright" is
  often a mix that is "too thin".
- **Presence and Air are protected.** Total cuts above 4 kHz are limited to
  about −2 dB per track, and only on tracks that are actually harsh there
  (over the reference by more than 3 dB in that band, *and* a big share of
  that band's energy). No high-frequency cuts on vocals and lead instruments
  unless they are the clear cause of harshness.
- **No wide treble cuts across many tracks.** High-shelf cuts are not used
  for matching. Top-end corrections use narrower bell cuts on the 1–2 tracks
  that cause the problem.
- **Clarity check every round.** After each round, MaskMap compares the mix's
  brightness and how clearly the vocal and lead tracks come through with the
  previous round. If a round made the mix duller or buried the vocal or lead,
  that round is undone and that move isn't tried again.
- **Don't chase the reference exactly.** It only works on bands that are
  outside the balanced zone (more than ±1.5 dB off), and it stops each band as
  soon as it is inside the zone, instead of forcing it all the way to 0 dB.
  The reference is a guide, not a template.
- **Prefer cuts on the cause, but don't only cut.** "Prefer cuts" applies to
  mud and boom. For a lack of clarity, small boosts on the right track (up to
  the +3 dB limit) are allowed instead of cutting everything around it.
- **Keep each track's level.** When a track gets a cut, its overall loudness is
  topped back up (by at most +1.5 dB) so the track doesn't get quieter and
  duller as a side effect. (Volume balance between tracks is Milestone 4b's
  job.)

### Extra tests
- A mix whose top end is brighter than a darker reference because its low end
  is too thin: matching must lift or rebalance the low end, not cut the highs
  across all tracks.
- Over a full matching run, the mix's brightness (energy above 4 kHz relative
  to the whole mix) must never drop more than 2 dB below where it started,
  unless the mix was harsh to begin with (over the reference by more than 3 dB
  there).
- A track named "Vocal" never gets a high-frequency cut unless it is the main
  cause of harshness.
- A round that makes the mix duller is undone automatically.
- The progress view redraws exactly once per round (check with the debug
  readout), and not at all when the window is closed.
