# Changelog

## v2.2.2 — Compile fix for Phone Finder RSSI

- Replaced `#include <host/ble_gap.h>` and direct `ble_gap_conn_rssi` use with the public NimBLE-Arduino 2.5.2 `NimBLEClient::getRssi()` API.
- Validate connection status and handle; reject unavailable RSSI readings.
- Preserve all 9 apps, Touch Study, Wi-Fi single-network reconnect, Nokia keyboard and Tactiva World fixes.
- Source-level and host simulation tests added. Not yet ESP32 cross-compiled on the target machine.

## v2.2.1 — Last Wi-Fi network + password visibility

- Added a SHOW/HIDE eye button to the classic Nokia Wi-Fi password keyboard (masked by default, tail preview for long input).
- Added `LastWiFiCore.h`: a versioned, checksummed, fixed-size record for exactly one SSID/password pair (108 bytes).
- Saves the last network **only after verified Wi-Fi success**; failed attempts do not replace it.
- Automatically attempts that saved network on boot without blocking the UI; original manual 2.4 GHz Wi-Fi scan remains available.
- Keeps the pending connection alive if the Control Center is closed before connection completes.
- Avoids repeat NVS writes when reconnecting with identical credentials, and wipes temporary password buffers when no longer needed.
- Updated firmware strings and Touch Study JSON `firmware` to `v2.2.1`.
- No changes to the 9 apps, World navigation, Touch Study RAM-only storage or Phone Finder BLE architecture.
- Host tests pass. Full ESP32-S3 compilation and device testing remain necessary.

## v2.2 — Phone Finder

- Added the ninth app **FINDER**, using the already paired iPhone BLE connection's RSSI.
- Introduced lightweight RSSI smoothing, near threshold with hysteresis and adjustable sensitivity.
- Added two symbolic dots and a brief NEARBY banner pulse; no claim of real-world phone coordinates or accurate distance in metres.
- Reused the shared NimBLE radio connection; no extra scanning, dedicated task, secondary touch driver or framebuffer.
- Preserved the eight original apps, World transition stability fixes, Wi-Fi keyboard and Tactiva Sense research tools.
- Updated the Touch Study export firmware label to `v2.2`.

## v2.1.1 — World transition stability

- Moved World-to-Apps rendering out of the touch callback.
- Deferred Pocket World state saves until after the navigation transition.
- Added boot reset diagnostics. Earlier release notes: `WORLD_TRANSITION_FIX.md`.

## v2.1 — Interaction and Wi-Fi

- Added RAM-only Touch Study submission and three-line cumulative graph.
- Reduced World background animation while preserving the cat.
- Added manual Wi-Fi scanning and Nokia multi-tap password input.
