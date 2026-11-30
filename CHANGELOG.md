# Changelog

## Milestone 1 — Project set-up and the Main/Send switch
- Windows VST3 project (CMake, Visual Studio 2022, 64-bit). The C++ runtime is built in, so no Visual C++ Redistributable is needed.
- One plugin with a mode switch at the top: **Main (master bus)** or **Send (track)**. New instances start in Send mode.
- Send mode: small window showing the track name (from the DAW, or type your own if the DAW doesn't share it), the track colour, and status/fixes placeholders.
- Main mode: full-size window with the **Reference Check** and **MaskMap** tabs (placeholders for now) and the "Apply recommended fixes" button (not active yet).
- The window resizes when you switch mode and remembers its size for each mode.
- Audio passes through completely untouched (bit-identical) in both modes. Zero latency.
- The mode, typed track name and window sizes are saved with your session.
- One DAW-visible parameter: "Fixes on/off" (does nothing yet).
- Automatic Windows build on GitHub Actions, with unit tests and a pluginval check (strictness 10).
