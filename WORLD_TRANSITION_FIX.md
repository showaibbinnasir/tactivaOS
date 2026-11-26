# Tactiva OS v2.1.1 — intermittent World → Apps reset mitigation

## What the v2.1 source revealed

The World / Apps tab change was redrawn immediately by `setHomeWorld()`, even
when called by the active GT911 gesture handler. The same path invoked
`PocketWorldApp::leave()`, which synchronously wrote up to seven Preferences
keys whenever the pet state was dirty. The large 480 × 480 PSRAM-backed launcher
repaint was part of the same navigation operation. Without an ESP32 crash log,
none of these is a proven root cause.

## Changes made

1. Queue tab changes. `setHomeWorld()` now sets a pending target only.
2. Apply transitions in `Shell::update()` after the touch releases and when the
   Control Center isn't active. The button inside World and the top status bar
   use the same guarded transition path.
3. Remove immediate NVS writes from `PocketWorldApp::leave()`. Save dirty World
   progress a minimum of 4 s after entering the Apps launcher, outside the
   repaint. Failed saves are rate limited to one attempt per 30 s.
4. Insert `yield()` checkpoints during the large launcher drawing operation.
5. Print reset reason at boot and before/after transition with free heap and PSRAM.

## Testing performed

- Host C++ mock test: `leave()` never writes Preferences immediately, and dirty
  state is saved later on an idle tick.
- Host C++ mock test: navigation request causes no immediate redraw, waits for
  finger release, and handles repeated toggles without a double redraw.
- Existing Nokia keyboard and 50-trial study core checks can be rerun in the
  QA folder.
- Source and ZIP integrity checks performed.

**Not performed:** full esp32:esp32:esp32s3 toolchain compilation, upload to
physical Waveshare board, electrical power analysis, or real reboot reproduction.

## Serial diagnosis if it continues

Open Serial Monitor at 115200 baud and reproduce the switch 20–30 times:

- `reset_reason=6` commonly indicates task watchdog; look for `Task watchdog`.
- `reset_reason=9` indicates brownout; inspect cable, 5 V source, backlight and
  power stability.
- `reset_reason=4` indicates a panic; obtain the `Guru Meditation` and backtrace.
- `reset_reason=3` indicates a software reset; investigate unexpected reboot calls.

These values are from standard ESP-IDF reset-reason enums used by Arduino-ESP32.
For uncertain cases, the full boot log and backtrace are more informative than
just a reset reason number.

**Do not disable watchdogs to make the symptom disappear.**
