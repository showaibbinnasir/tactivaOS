#pragma once
#include <Arduino.h>
#include <NimBLEDevice.h>
#include "MusicApp.h"

// NimBLE-Arduino 2.x. One BLE owner. Standalone owns it; OS calls attach() on
// its EXISTING NimBLEServer and forwards connection/auth/disconnection events.
// Do NOT create another BLE server when integrating into an ANCS/Battery OS.
class AMSConnector {
 public:
  void attach(NimBLEServer* server, MusicApp* ui);
  // If OS already called server->getClient(), pass that same pointer! NimBLE
  // only supports one server-side GATT client wrapper for this link.
  void attachExistingClient(NimBLEServer* server, NimBLEClient* existingClient, MusicApp* ui);
  // Standalone BLE bootstrap only. Call instead of attach() if no OS BLE manager exists.
  bool startStandalone(const char* advertisedName = "SoundWave S3");
  void onConnected(uint16_t connHandle);
  void onAuthenticated(uint16_t connHandle, bool encrypted);
  void onDisconnected(uint16_t connHandle);
  void tick();
  void sendCommand(uint8_t id);
  static void commandFromUI(uint8_t id, void* ctx);
  bool ready() const { return ready_; }

 private:
  struct Update { uint8_t entity = 255, attribute = 255, flags = 0; char text[180] = {}; };
  static constexpr uint8_t kQueueSize = 12;
  Update updates_[kQueueSize];
  uint8_t qRead_ = 0, qWrite_ = 0;
  portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
  NimBLEServer* server_ = nullptr;
  NimBLEClient* client_ = nullptr;
  NimBLERemoteCharacteristic* cmdChar_ = nullptr;
  NimBLERemoteCharacteristic* entityChar_ = nullptr;
  MusicApp* ui_ = nullptr;
  volatile bool connected_ = false, encrypted_ = false;
  volatile uint16_t handle_ = 0xFFFF;
  bool ready_ = false, securityStarted_ = false, triedDiscovery_ = false;
  bool usesOsClient_ = false;
  uint32_t lastAttempt_ = 0, connectedAt_ = 0, supported_ = 0;
  bool knownCommands_ = false;
  void discover();
  void receive(uint8_t entity, uint8_t attr, uint8_t flags, const uint8_t* bytes, size_t len);
  bool pop(Update& out);
  void apply(const Update& u);
  static AMSConnector* active_;
  static void entityNotification(NimBLERemoteCharacteristic*, uint8_t*, size_t, bool);
  static void commandNotification(NimBLERemoteCharacteristic*, uint8_t*, size_t, bool);
};
