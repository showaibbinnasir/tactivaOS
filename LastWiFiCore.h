#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// One versioned binary record for the last successfully joined Wi-Fi network.
// No Arduino dependencies, dynamic allocations, or scan history.
// The checksum detects accidental corruption; it is NOT encryption or authentication.
namespace LastWiFi {
static const uint32_t kMagic = 0x54415746u; // "TAWF"
static const uint8_t kVersion = 1;
struct Record {
  uint32_t magic;
  uint8_t version;
  uint8_t secured;
  char ssid[33];       // 32-byte Wi-Fi SSID + NUL
  char password[64];   // 63-character WPA passphrase + NUL, empty for open networks
  uint32_t checksum;
};

inline uint32_t checksum(const Record &r) {
  const uint8_t *bytes = reinterpret_cast<const uint8_t *>(&r);
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < offsetof(Record, checksum); ++i) {
    h ^= bytes[i];
    h *= 16777619u;
  }
  return h;
}
inline size_t boundedLen(const char *p, size_t maximum) {
  if (!p) return 0;
  size_t i = 0;
  while (i < maximum && p[i]) ++i;
  return i;
}
inline bool make(Record &r, const char *ssid, const char *password, bool secured) {
  memset(&r, 0, sizeof(r));
  const size_t sn = boundedLen(ssid, 33);
  const size_t pn = boundedLen(password, 64);
  if (!ssid || !sn || sn > 32 || !password || pn > 63) return false;
  if ((secured && pn < 8) || (!secured && pn != 0)) return false;
  r.magic = kMagic;
  r.version = kVersion;
  r.secured = secured ? 1 : 0;
  memcpy(r.ssid, ssid, sn);
  memcpy(r.password, password, pn);
  r.checksum = checksum(r);
  return true;
}
inline bool valid(const Record &r) {
  if (r.magic != kMagic || r.version != kVersion || r.secured > 1 ||
      r.checksum != checksum(r)) return false;
  const size_t sn = boundedLen(r.ssid, 33);
  const size_t pn = boundedLen(r.password, 64);
  if (!sn || sn > 32 || pn > 63 ||
      (r.secured && pn < 8) || (!r.secured && pn != 0)) return false;
  return r.ssid[sn] == '\0' && r.password[pn] == '\0';
}
inline bool equal(const Record &a, const Record &b) {
  return valid(a) && valid(b) && memcmp(&a, &b, sizeof(Record)) == 0;
}
inline void wipe(Record &r) {
  volatile uint8_t *p = reinterpret_cast<volatile uint8_t *>(&r);
  for (size_t i=0; i<sizeof(r); ++i) p[i] = 0;
}
} // namespace LastWiFi
