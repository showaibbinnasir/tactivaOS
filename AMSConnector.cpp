#include "AMSConnector.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

namespace {
const NimBLEUUID AMS_UUID("89D3502B-0F36-433A-8EF4-C502AD55F8DC");
const NimBLEUUID COMMAND_UUID("9B3C81D8-57B1-4A8A-B8DF-0E56F7CA51C2");
const NimBLEUUID UPDATE_UUID("2F7CABCE-808D-411F-9A0C-BB92BA96C102");
// Player attributes: name(0), playback info(1), volume(2)
const uint8_t SUB_PLAYER[] = {0,0,1,2};
// Track attributes: artist(0), album(1), title(2), duration(3)
const uint8_t SUB_TRACK[]  = {2,0,1,2,3};

// Dedicated test-sketch BLE event bridge; never wire this to an OS which already
// owns its NimBLEServerCallbacks.
class StandaloneBLECallbacks : public NimBLEServerCallbacks {
 public:
  explicit StandaloneBLECallbacks(AMSConnector* owner) : owner_(owner) {}
  void onConnect(NimBLEServer*, NimBLEConnInfo& info) override {
    Serial.printf("BLE connected, handle=%u\n", info.getConnHandle());
    owner_->onConnected(info.getConnHandle());
  }
  void onAuthenticationComplete(NimBLEConnInfo& info) override {
    Serial.printf("BLE authentication: encrypted=%d\n", info.isEncrypted());
    owner_->onAuthenticated(info.getConnHandle(), info.isEncrypted());
  }
  void onDisconnect(NimBLEServer*, NimBLEConnInfo& info, int reason) override {
    Serial.printf("BLE disconnected, reason=%d\n", reason);
    owner_->onDisconnected(info.getConnHandle());
  }
 private:
  AMSConnector* owner_;
};
} // namespace

AMSConnector* AMSConnector::active_ = nullptr;

void AMSConnector::attach(NimBLEServer* server, MusicApp* ui) {
  server_ = server; client_ = nullptr; usesOsClient_ = false; ui_ = ui; active_ = this;
  if (ui_) {
    ui_->setCommandHandler(commandFromUI, this);
    ui_->setLink(MusicApp::WAITING);
  }
}
void AMSConnector::attachExistingClient(NimBLEServer* server, NimBLEClient* existingClient, MusicApp* ui) {
  attach(server, ui);
  client_ = existingClient; usesOsClient_ = true;
}
bool AMSConnector::startStandalone(const char* name) {
  if (!ui_ || server_) return false;
  NimBLEDevice::init(name);
  NimBLEDevice::setSecurityAuth(true, false, true); // bonding, no MITM (Just Works), SC
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);
  NimBLEDevice::setPower(6);
  server_ = NimBLEDevice::createServer();
  if (!server_) return false;
  server_->setCallbacks(new StandaloneBLECallbacks(this));
  server_->advertiseOnDisconnect(true);

  // Soliciting the Apple notification/media relationship uses the familiar
  // 128-bit Apple notification service UUID in advertisement (as in the
  // NimBLE-Arduino ANCS example). Actual AMS service is on iPhone, NOT ESP32.
  NimBLEAdvertisementData ad;
  ad.setFlags(0x06);
  ad.addServiceUUID(NimBLEUUID("7905F431-B5CE-4E99-A40F-4B1E122D00D0"));
  NimBLEAdvertisementData scan;
  scan.setName(name);
  auto* adv = server_->getAdvertising();
  adv->setAdvertisementData(ad);
  adv->setScanResponseData(scan);
  if (!adv->start()) { Serial.println("AMS: start advertising failed"); return false; }
  Serial.printf("BLE advertising as %s; pair in iPhone Bluetooth Settings\n", name);
  return true;
}
void AMSConnector::onConnected(uint16_t h) {
  handle_ = h; connected_ = true; encrypted_ = false;
  ready_ = false; securityStarted_ = false; triedDiscovery_ = false;
  connectedAt_ = millis();
  cmdChar_ = nullptr; entityChar_ = nullptr;
  if (!usesOsClient_) client_ = nullptr;
  // BLE callbacks run on a different task. UI updates happen in tick().
}
void AMSConnector::onAuthenticated(uint16_t h, bool secure) {
  if (!connected_ || h != handle_) return;
  encrypted_ = secure;
  if (secure) Serial.println("AMS: secure connection established");
  else Serial.println("AMS: security failed, check iPhone pairing");
}
void AMSConnector::onDisconnected(uint16_t h) {
  if (h != handle_) return;
  connected_ = false; encrypted_ = false;
  ready_ = false; securityStarted_ = false; triedDiscovery_ = false;
  cmdChar_ = nullptr; entityChar_ = nullptr;
  if (!usesOsClient_) client_ = nullptr;
  portENTER_CRITICAL(&mux_); qWrite_ = qRead_ = 0; portEXIT_CRITICAL(&mux_);
  // Never draw from the Bluetooth callback thread.
}
void AMSConnector::receive(uint8_t entity, uint8_t attr, uint8_t flags, const uint8_t* bytes, size_t len) {
  if (!bytes) return;
  Update u; u.entity=entity; u.attribute=attr; u.flags=flags;
  size_t size = len < sizeof(u.text)-1 ? len : sizeof(u.text)-1;
  memcpy(u.text, bytes, size); u.text[size] = 0;
  portENTER_CRITICAL(&mux_);
  uint8_t next=(uint8_t)((qWrite_+1)%kQueueSize);
  if(next == qRead_) qRead_=(uint8_t)((qRead_+1)%kQueueSize); // newest wins
  updates_[qWrite_] = u;
  qWrite_=next;
  portEXIT_CRITICAL(&mux_);
}
bool AMSConnector::pop(Update& out) {
  portENTER_CRITICAL(&mux_);
  if (qRead_ == qWrite_) { portEXIT_CRITICAL(&mux_); return false; }
  out=updates_[qRead_]; qRead_=(uint8_t)((qRead_+1)%kQueueSize);
  portEXIT_CRITICAL(&mux_); return true;
}
void AMSConnector::entityNotification(NimBLERemoteCharacteristic*, uint8_t* b, size_t len, bool) {
  if (active_ && b && len >= 3) active_->receive(b[0],b[1],b[2],b+3,len-3);
}
void AMSConnector::commandNotification(NimBLERemoteCharacteristic*, uint8_t* b, size_t len, bool) {
  if (!active_ || !b) return;
  uint32_t mask=0;
  for (size_t i=0;i<len;i++) if (b[i] < 32) mask |= (1UL<<b[i]);
  active_->supported_=mask;
  active_->knownCommands_=true;
  Serial.printf("AMS supported commands mask: 0x%08lX\n", (unsigned long)mask);
}
void AMSConnector::discover() {
  if (!connected_ || !encrypted_ || !server_) return;
  if (!client_) client_ = server_->getClient(handle_);
  if (!client_ || !client_->isConnected()) return;
  Serial.println("AMS: discovering iPhone Apple Media Service...");
  auto* service=client_->getService(AMS_UUID);
  if (!service) { Serial.println("AMS: service not yet available"); return; }
  cmdChar_=service->getCharacteristic(COMMAND_UUID);
  entityChar_=service->getCharacteristic(UPDATE_UUID);
  if (!cmdChar_ || !entityChar_) {
    Serial.println("AMS: missing command or update characteristic");
    cmdChar_=nullptr; entityChar_=nullptr; return;
  }
  if (!cmdChar_->subscribe(true, commandNotification) ||
      !entityChar_->subscribe(true, entityNotification)) {
    Serial.println("AMS: subscribe failed. Verify iPhone bond/encryption");
    cmdChar_=nullptr; entityChar_=nullptr; return;
  }
  if (!entityChar_->writeValue(SUB_PLAYER, sizeof(SUB_PLAYER), true) ||
      !entityChar_->writeValue(SUB_TRACK, sizeof(SUB_TRACK), true)) {
    Serial.println("AMS: entity subscription write failed");
    cmdChar_=nullptr; entityChar_=nullptr; return;
  }
  ready_=true;
  Serial.println("AMS READY - start Spotify playback on iPhone");
  if (ui_) ui_->setLink(MusicApp::READY);
}
void AMSConnector::apply(const Update& u) {
  if(!ui_) return;
  if(u.entity==0) {
    if(u.attribute==0) ui_->setPlayer(u.text);
    else if(u.attribute==1) {
      // CSV spec: playbackState,rate,elapsed
      int state=0; float rate=0, elapsed=0;
      if(sscanf(u.text, "%d,%f,%f",&state,&rate,&elapsed)==3)
        ui_->setPlayback(state,rate,elapsed);
    } else if(u.attribute==2) ui_->setVolume(strtof(u.text,nullptr));
  } else if(u.entity==2) {
    if(u.attribute==0) ui_->setArtist(u.text);
    else if(u.attribute==1) ui_->setAlbum(u.text);
    else if(u.attribute==2) ui_->setTitle(u.text);
    else if(u.attribute==3) ui_->setDuration(strtof(u.text,nullptr));
  }
  if(u.flags & 1) Serial.println("AMS: metadata was truncated by iPhone");
}
void AMSConnector::tick() {
  Update update;
  // Limit notifications per frame to avoid long pauses in GUI updates.
  for(int n=0;n<6 && pop(update);++n) apply(update);
  if (!connected_) { if (ui_) ui_->setLink(MusicApp::WAITING); return; }
  if (ready_) {
    if (ui_) ui_->setLink(MusicApp::READY);
    return;
  }
  if (ui_) ui_->setLink(encrypted_ ? MusicApp::SEARCHING : MusicApp::PAIRING);
  uint32_t now=millis();
  if (!securityStarted_) {
    securityStarted_=true;
    Serial.println("AMS: requesting secure/bonded BLE connection...");
    NimBLEDevice::startSecurity(handle_); // async callback onAuthenticationComplete
    return;
  }
  if (!encrypted_) return;
  if (now-lastAttempt_ < 3000 && triedDiscovery_) return;
  lastAttempt_=now; triedDiscovery_=true;
  if (ui_) ui_->setLink(MusicApp::SEARCHING);
  discover();
  if (!ready_ && now-connectedAt_ > 12000 && ui_) ui_->setLink(MusicApp::UNAVAILABLE);
}
void AMSConnector::sendCommand(uint8_t id) {
  if(!ready_ || !connected_ || !cmdChar_) return;
  if(knownCommands_ && id<32 && !(supported_ & (1UL<<id))) {
    Serial.printf("AMS: command %u not supported by current player\n",id); return;
  }
  uint8_t val=id;
  if (!cmdChar_->writeValue(&val, 1, true)) Serial.printf("AMS: command %u write failed\n",id);
}
void AMSConnector::commandFromUI(uint8_t id, void* ctx) {
  if(ctx) static_cast<AMSConnector*>(ctx)->sendCommand(id);
}
