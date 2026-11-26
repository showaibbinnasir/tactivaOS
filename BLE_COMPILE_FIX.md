# Tactiva OS v2.2.2 — Phone Finder RSSI compile fix

## Reported Arduino error

```text
fatal error: host/ble_gap.h: No such file or directory
```

The v2.2.1 sketch added `#include <host/ble_gap.h>` and called `ble_gap_conn_rssi()` directly. Arduino library discovery does not expose this NimBLE internal header to the sketch. **It is not a missing dependency to install manually.**

## Fix

Remove the private header include, and use the publicly exposed `NimBLEClient::getRssi()` method. The firmware already retains `phoneClient` from `NimBLEServer::getClient(info)` when the iPhone connects. The firmware checks that the client is connected and its handle matches the active iPhone connection. Returns from `getRssi()` outside −110..−15 dBm, including error value 0, are treated as unavailable rather than nearby. There is no additional scan or BLE connection.

Reference: NimBLE-Arduino 2.5.2 `src/NimBLEClient.h` declares `int getRssi() const`, and its implementation returns 0 on an unsuccessful query. NimBLE-Arduino 2.5.2 `src/NimBLEServer.cpp` implements `getClient(info)` as a connected reverse-GATT client.

## User setup

Keep **NimBLE-Arduino 2.5.2**, **Arduino-ESP32 3.2.0**, **Arduino_GFX 1.6.0**, the board's `pin_config.h`, **16MB flash / OPI PSRAM / Huge APP**. Open `Tactiva_OS_v2_2_2/Tactiva_OS_v2_2_2.ino`, not the older v2.2.1 sketch. No changes to Wi-Fi credentials or Preferences storage.

## Test status

The RSSI wrapper is tested against a C++ mock, and existing desktop firmware logic tests are rerun. A complete ESP32-S3 cross-compilation and physical iPhone connection test remain necessary.
