# Tactiva OS v2.2.2 — Wi-Fi enhancement notes

**Source baseline:** Tactiva OS v2.2 Phone Finder release. The existing nine applications remain unchanged.

## Keyboard UI

- A small eye icon with SHOW/HIDE toggle is at `x=365..448`, `y=129..172` on the password page.
- Password visibility defaults to **off** when selecting each secured network. It resets on connect, cancel and when leaving the Control Center.
- Input uses the same `NokiaKeypad` component; only presentation changes. Entries exceeding 24 characters show `...` plus their final 21 characters while visible. A numeric count indicates total length.

## One-network persistence

- Namespace: `tactiva_wifi` / NVS key: `last`.
- Record: 108 bytes including SSID (max 32 bytes), password (max 63 characters), format version, security flag and a non-cryptographic integrity checksum.
- Exactly **one** record is overwritten after a different network joins successfully. The record is NOT updated when selecting a network, entering a password, or failing to join.
- An equal record is not written again. No Wi-Fi history is accumulated in `Preferences`. The existing app data stored elsewhere (Tactiva World, high scores and Tactiva Sense preferences) is unchanged.
- A restart initiates a **non-blocking** saved-credential attempt, timeout 20 seconds. Once connected, standard `WiFi.setAutoReconnect(true)` handles later transient dropouts.
- Manual Wi-Fi selection remains available. The previous good record is preserved if the new join fails.
- Closing the drawer during connection does not cancel saving when the join succeeds. Choosing another network or explicitly turning Wi-Fi off cancels that pending attempt.
- Turning Wi-Fi off does not forget the last saved record. The network will be tried on the next reboot.

## Security and validation

- This record is stored in **Preferences NVS**, not in a protected password vault. It may be recoverable from flash unless the board is configured for flash encryption. The checksum detects accidental corruption only.
- Do not print secrets in Serial messages, put them in source code, or share a flash image containing private network credentials.
- Source-level tests verify keyboard operations and one-record integrity. An integration test compiles the firmware's Wi-Fi state logic with mock NVS and radio.
- **Not hardware-tested** with actual router association or a complete ESP32-S3 Arduino build in this environment. Verify v2.2.2 on your board and share compilation/reset logs if any issue occurs.
