# Phone Finder: design and implementation notes

- **API:** Existing `Phone::osPhoneHandle` (NimBLE central/client connection to the iPhone) queried via the public `NimBLEClient::getRssi()` API on the Arduino main loop; no second GATT client/scan. RSSI readings are valid only when `Phone::isConnected()`.
- **Sampling:** At most one RSSI query per second when Finder is foreground and the Control Center is closed. Missing/invalid readings do not count towards proximity. After 4 seconds without a valid sample, clear the display's distance-like indicators and show a waiting state.
- **Smoothing:** EMA = `0.6 * previous + 0.4 * new` RSSI dBm.
- **Near threshold:** Default -60 dBm; adjust in 5 dB steps between -75 and -45 dBm. A nearby event requires three consecutive EMA readings at or above threshold.
- **Hysteresis:** A previously nearby signal must drop at least 8 dB below threshold for three consecutive readings before the next nearby transition is possible. This reduces flicker at the threshold.
- **Alert:** Displays `YOUR PHONE IS AROUND HERE!` and pulses a coloured banner for up to 2.4 seconds (450 ms per on/off phase); it does not flash the full screen and does not play sound. ACK stops the pulse until the signal exits and re-enters the nearby zone.
- **Two-dot visualization:** A fixed local dot is displayed at x=104, and the iPhone dot is mapped between x≈183 (strong RSSI) and x≈401 (weak RSSI). This is a one-dimensional *signal-strength metaphor*, not 2D tracking, true separation, compass direction, or a triangulation measurement.
- **Other apps:** All old apps preserved, no new sensor, audio codec, memory-intensive framebuffer, or NVS writes. Status bar y=0..47 and Control Center remain under Shell ownership.
- **Privacy:** Only the current RSSI value is kept in RAM. No logging and no remote upload.

## If no signal appears

1. Confirm Bluetooth is enabled in Control Center and the iPhone is listed as connected in Tactiva's notification dashboard.
2. Check that iOS allows and keeps the Bluetooth connection alive. ANCS discovery success is not required for RSSI if a link is established.
3. Open Serial Monitor at 115200. A nearby event prints `[PhoneFinder] Near signal detected ...`.
4. If iPhone is disconnected, the app cannot independently locate it. BLE RSSI requires an active link for this implementation.

## Test matrix

- [ ] Connect iPhone; Finder reports dBm, dot position changes as phone approaches.
- [ ] Place phone behind walls, in a pocket, and rotate orientations. Observe unavoidable variation.
- [ ] Disconnect Bluetooth; Finder immediately changes to paired-device-unavailable status.
- [ ] Adjust threshold +/- 5 and confirm no alert occurs on a single spike.
- [ ] Exit Finder, switch World → Apps repeatedly, open Control Center, return Finder.
- [ ] Check iPhone ANCS notifications, SoundWave and all other apps unchanged.

This version has host tests but no verified physical-device measurements.
