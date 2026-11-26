# Tactiva OS v2.2.2 — NimBLE Phone Finder RSSI build fix

A maintenance update to v2.2. **All nine apps, Tactiva Sense, Phone Finder, World, and Touch Study remain included.**

A complete source release of **Tactiva OS** for Waveshare ESP32-S3-Touch-LCD-4B, built from the previous v2.1.1 World-transition-stability release.

## v2.2.2: Phone Finder build compatibility

- Replaced the unavailable direct `<host/ble_gap.h>` include and `ble_gap_conn_rssi` call with NimBLE-Arduino 2.5.2 public `NimBLEClient::getRssi()` method.
- No changes to the phone finder proximity algorithm, existing BLE sharing, Wi-Fi credential storage, or application interfaces.

## Retained from v2.2.1: Wi-Fi keyboard and reconnect

- Open **Control Center → Wi-Fi → choose a secured network**. The classic Nokia multi-tap keyboard now includes an **eye / SHOW** control beside the password field. Tap it to reveal your entered characters, and **HIDE** to mask them again. Passwords are masked by default. For long passwords, the preview shows the last 21 characters with `...`; the character count remains visible. The 12-key layout, `*` mode switching, and `#` delete remain unchanged.
- Tactiva remembers **only the last successfully connected network**: one small, versioned **108-byte record** in ESP32 Preferences under namespace `tactiva_wifi`, key `last`. It contains the SSID and passphrase (if secured), not a list of networks or previous attempts.
- The record is written **only after a successful connection**, and is not rewritten if the same credentials are already stored. A failed new password does not overwrite the previous record. A connection finishing after the Control Center closes is still remembered.
- On each boot the firmware attempts a **non-blocking reconnect** to that saved network, up to 20 seconds. The regular Wi-Fi picker still lets you choose a new network at any time. A successful new choice replaces the old stored record.
- Pressing **WI-FI OFF** disconnects for the current run but does **not** erase the saved network: a subsequent reboot will try it again. For an intentionally forgotten network, use a flash/NVS erase or a future dedicated "Forget Network" control.
- `WiFi.persistent(false)` remains enabled to prevent the Arduino Wi-Fi stack from storing its *own* history. The only Tactiva Wi-Fi credential record is the explicit single Preferences blob.

**Security:** ESP32 Preferences/NVS data is *not automatically encrypted*. The passphrase is masked on-screen by default and never printed to Serial, but someone with physical access to unprotected flash may be able to recover the saved password. Do not use personal or high-security network credentials on untrusted hardware without enabling ESP32 flash encryption and related protections. The eye control will display the password to anyone looking at the screen when SHOW is selected.

**Compatibility:** 2.4 GHz personal WPA networks with 8–63-character passphrases and open networks. No WEP, enterprise login, hidden-SSID entry, captive-portal login, or 5 GHz support. If your router uses a 64-character hexadecimal PSK, this Nokia keyboard does not currently support that form.

### Recommended device test

1. Connect to your network using the Nokia keyboard. Enter several characters, tap **SHOW** to verify the spelling, then **HIDE** and press CONNECT.
2. Wait for **CONNECTED**. Restart the board and confirm it reconnects without typing the password.
3. Choose another network and connect successfully; restart to confirm that *new* network is used.
4. Enter an incorrect password for a third network; confirm that the previous successfully joined network remains the saved one after restarting.
5. Open World, all nine apps, and Phone Finder to check that Wi-Fi work hasn't affected touch and navigation.

## New: FINDER (ninth application)

- Open **Apps → FINDER**, after pairing the iPhone with the Tactiva Bluetooth dashboard (Control Center BLE enabled).
- Reads the RSSI (signal strength in dBm) of **the existing iPhone BLE connection** via `NimBLEClient::getRssi()` on the existing reverse-GATT client; it does **not** scan advertisements, establish another BLE connection, or create a second BLE stack.
- Draws **two symbolic dots**: a fixed Tactiva dot, and an iPhone dot that moves closer when the signal strengthens. **These are not real positions on a map or a direction finder.**
- Uses an exponentially smoothed signal, three consecutive strong samples before entering the NEARBY state, and an 8 dB hysteresis margin before exiting.
- When near is detected, displays `YOUR PHONE IS AROUND HERE!` and briefly pulses the banner (not the entire screen). There is no speaker alert or iPhone-ringing command.
- Buttons: `-5` makes the threshold 5 dB more permissive; `+5` makes it 5 dB stricter; `ACK` dismisses the current pulse. Default: **-60 dBm**. Range: -75 through -45 dBm.
- Polls the existing BLE link no faster than once per 1000 ms while Finder is open. Requires the iPhone **to remain connected**. An unconnected phone has no RSSI, so the app says that the signal is unavailable.
- Does not log phone movements, physical location, or personal identifiers. No flash writes, new background tasks, extra display canvas, new Wi-Fi requirements, or independent BLE scans.

### Important limits

RSSI is **not an accurate distance estimate**. Walls, pockets, the human body, the iPhone model, radio power, nearby Wi-Fi, and device orientation affect it. The two dots show the strength of a *single radio signal*, not distance in metres or movement direction. In some environments, signal may get stronger when moving farther away. Tune the sensitivity by testing with your own iPhone near the expected search area. This is not an alternative to Apple's Find My system.

The existing Tactiva BLE connection depends on Apple's ANCS behaviour and the user's Bluetooth permission/pairing settings. Reconnection after losing the link depends on iOS and the existing firmware. The app does not locate a disconnected or powered-off phone.

## Existing features retained

- Tactiva World with a locally animated cat and static background
- Clock, Pixel Hopper PLUS, Skycast weather, iPhone notifications, PulseCalc, InkPad, SoundWave, and the 50-target Touch Study
- Tactiva Sense (formerly RainbowTouch) Normal, Steady, Large Targets and Precision modes
- Control Center, manually chosen 2.4 GHz Wi-Fi networks and Nokia-style password entry
- World → Apps deferred navigation and deferred pet-state saving (v2.1.1 stability update)
- Touch Study RAM-only sessions, three cumulative result lines, USB Serial JSON export

## Installation

1. Extract `Tactiva_OS_v2_2_2_Project.zip`.
2. Open `Tactiva_OS_v2_2_2/Tactiva_OS_v2_2_2.ino` in Arduino IDE. **All** `.cpp` and `.h` files must remain next to the `.ino`, including the three new `PhoneFinder*` files and `emoji_assets.h`.
3. Use Waveshare ESP32-S3-Touch-LCD-4B and the settings from your v2.1.1 working build: **16 MB Flash / Huge APP / OPI PSRAM**.
4. Required versions used by the original project: Arduino-ESP32 **3.2.0**, GFX Library for Arduino **1.6.0**, NimBLE-Arduino **2.5.2**, ArduinoJson v7. Supply the same `pin_config.h` / board library as v2.1.1.
5. Compile, back up your currently working firmware, then upload v2.2.2 over USB. Open Serial Monitor at **115200** baud.
6. Confirm Apps, World, Notifications and SoundWave still work. Pair your iPhone and open FINDER. Observe signal values and movement of the phone dot as you walk closer/farther. Adjust sensitivity if necessary.

## Verification status

Host `g++` tests cover last-network record integrity, simulated Wi-Fi save/restore/replace, Nokia multi-tap input, and RSSI smoothing/hysteresis, filter reset, UI drawing API, threshold buttons, the existing Touch Study core and World navigation. A static integration test checks that the new app is wired into the launcher, lifecycle, shell gestures and the shared BLE connection.

**Not yet verified:** Full Arduino-ESP32 cross-compilation with all installed libraries, physical iPhone connection RSSI behaviour, and on-device responsiveness or battery usage. A desktop mock test is not a substitute for those checks. If the sketch fails to compile, share the complete error output.

## Research considerations

The phone-finder feature is a practical proximity demonstration, **not evidence of precise localization**. Avoid recording any RSSI or identifying device details in Touch Study participant data without explicit consent and a reason in the study protocol.

See `PHONE_FINDER_TECHNICAL_NOTES.md` for thresholds, behavior and limitations.
