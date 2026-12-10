#include "companion.h"
#include "config.h"
#include "auto_sync.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <atomic>

namespace {
companion::Data data;
companion::Decoder decoder;
NimBLEServer* server = nullptr;
NimBLECharacteristic *input = nullptr, *status = nullptr;
QueueHandle_t frames;
struct Frame {
  uint16_t connection;
  uint32_t generation;
  uint8_t size;
  uint8_t bytes[20];
};
std::atomic<uint8_t> events(0);
// Remote diagnostics for /api/status (no addresses or codes exposed).
std::atomic<uint32_t> connectCount(0), rejectCount(0), pairCount(0),
    authFailCount(0);
uint8_t syncPage = 0;
std::atomic<bool> connected(false), authenticated(false), subscribed(false),
    suspended(false), needPin(false), disconnected(false);
std::atomic<uint16_t> connection(0xffff);
std::atomic<uint32_t> generation(0), pin(0), windowUntil(0);
Preferences preferences;
ble_addr_t owner = {};
bool hasOwner = false;
portMUX_TYPE ownerLock = portMUX_INITIALIZER_UNLOCKED;
bool keyDown = false;
uint32_t releaseAt = 0, lastPhoto = 0, noticeUntil = 0, forgetUntil = 0;
const char* notice = "";
const char* photoStatus = "idle";
const char* uuidService = "6d6b0001-7b1e-4d31-9a7f-8e4ad0a4a101";
uint64_t monotonic() { return uint64_t(esp_timer_get_time() / 1000); }
bool windowOpen(uint32_t now) { return int32_t(windowUntil.load() - now) > 0; }
// Replacing an existing owner needs a window opened by a button press (or the
// USB "pair" command), not the automatic window at boot.
std::atomic<bool> replaceAllowed(false);
// v0.4.9: a code asked for by hand (RIGHT 3 s / USB "pair") stays on the OLED
// even while the iPhone is connected, until a new owner pairs or the window ends.
std::atomic<bool> codeRequested(false);

void show(const char* text, uint32_t now) {
  notice = text;
  noticeUntil = now + 1800;
}
bool isOwner(const ble_addr_t& address) {
  portENTER_CRITICAL(&ownerLock);
  bool same = hasOwner && ble_addr_cmp(&owner, &address) == 0;
  portEXIT_CRITICAL(&ownerLock);
  return same;
}
bool ownerExists() {
  portENTER_CRITICAL(&ownerLock);
  bool result = hasOwner;
  portEXIT_CRITICAL(&ownerLock);
  return result;
}
bool mayPair(const ble_addr_t& address, uint32_t now) {
  if (isOwner(address)) return true;
  if (!windowOpen(now)) return false;
  return !ownerExists() || replaceAllowed.load();
}
void releaseKey() {
  if (keyDown && input) {
    uint8_t zero[2] = {0};
    input->setValue(zero, 2);
    if (authenticated && subscribed) input->notify();
  }
  keyDown = false;
}
class ReportCallbacks : public NimBLECharacteristicCallbacks {
  void onSubscribe(NimBLECharacteristic*, ble_gap_conn_desc*,
                   uint16_t value) override {
    subscribed = (value & 1) != 0;
  }
};
class ReceiveCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* c, ble_gap_conn_desc* desc) override {
    if (!authenticated || suspended || !desc->sec_state.encrypted ||
        !desc->sec_state.authenticated || !isOwner(desc->peer_id_addr))
      return;
    std::string bytes = c->getValue();
    if (bytes.size() > 20) return;
    Frame f = {};
    f.connection = desc->conn_handle;
    f.generation = generation;
    f.size = bytes.size();
    memcpy(f.bytes, bytes.data(), bytes.size());
    if (xQueueSend(frames, &f, 0) != pdTRUE)
      server->disconnect(desc->conn_handle);
  }
};
class ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* s, ble_gap_conn_desc* desc) override {
    ++generation;
    connection = desc->conn_handle;
    connected = true;
    authenticated = false;
    subscribed = false;
    ++connectCount;
    // v0.4.8: while the physical pairing window is open, any phone may pair
    // and becomes the new owner (replacing the old one). Outside the window
    // only the stored owner is accepted.
    if (!mayPair(desc->peer_id_addr, millis())) {
      ++rejectCount;
      events |= kEventRejected;
      s->disconnect(desc->conn_handle);
      return;
    }
    s->updateConnParams(desc->conn_handle, 12, 24, 0, 400);
    NimBLEDevice::startSecurity(desc->conn_handle);
  }
  void onDisconnect(NimBLEServer*) override {
    ++generation;
    connected = false;
    authenticated = false;
    subscribed = false;
    connection = 0xffff;
    disconnected = true;
    NimBLEDevice::startAdvertising();
  }
  uint32_t onPassKeyRequest() override {
    needPin = true;
    events |= kEventPasskey;
    return pin;
  }
  void onAuthenticationComplete(ble_gap_conn_desc* desc) override {
    if (!desc->sec_state.encrypted || !desc->sec_state.authenticated ||
        !desc->sec_state.bonded) {
      ++authFailCount;
      server->disconnect(desc->conn_handle);
      return;
    }
    if (!isOwner(desc->peer_id_addr)) {
      if (!mayPair(desc->peer_id_addr, millis()) ||
          preferences.putBytes("owner", &desc->peer_id_addr, sizeof(owner)) !=
              sizeof(owner)) {
        server->disconnect(desc->conn_handle);
        return;
      }
      portENTER_CRITICAL(&ownerLock);
      owner = desc->peer_id_addr;
      hasOwner = true;
      portEXIT_CRITICAL(&ownerLock);
      ++pairCount;
    }
    codeRequested = false;  // Any successful pairing/re-auth hides the code.
    authenticated = true;
    events |= kEventPaired;
  }
};
}  // namespace
const companion::Data& companionData() { return data; }
bool companionConnected() { return authenticated; }
bool companionHidReady() { return authenticated && subscribed && !suspended; }
const char* companionPhotoStatus() { return photoStatus; }
uint32_t companionPin() { return pin; }
uint32_t companionLastPhotoMs() { return lastPhoto; }
uint8_t companionTakeEvents() { return events.exchange(0); }
void companionDiagnostics(char* out, size_t size) {
  const bool advertising = NimBLEDevice::getAdvertising()->isAdvertising();
  snprintf(out, size,
           "{\"advertising\":%s,\"connected_link\":%s,\"bonds\":%d,"
           "\"connects\":%lu,\"rejected\":%lu,\"paired\":%lu,"
           "\"auth_failed\":%lu,\"tx_dbm\":9}",
           advertising ? "true" : "false", connected ? "true" : "false",
           NimBLEDevice::getNumBonds(), (unsigned long)connectCount.load(),
           (unsigned long)rejectCount.load(), (unsigned long)pairCount.load(),
           (unsigned long)authFailCount.load());
}
bool companionOwnerSet() { return ownerExists(); }
uint32_t companionPairSecondsLeft(uint32_t now) {
  return windowOpen(now) ? (windowUntil.load() - now + 999) / 1000 : 0;
}
uint8_t companionTakeSyncPage() {
  uint8_t result = syncPage;
  syncPage = 0;
  return result;
}
bool companionPinVisible(uint32_t now) { return windowOpen(now); }
bool companionCodeRequested(uint32_t now) { return codeRequested && windowOpen(now); }
// The code stays valid until the window ends; only its OLED page is hidden.
void companionCodeUsed() { codeRequested = false; }
const char* companionNotice(uint32_t now) {
  if (forgetUntil && int32_t(forgetUntil - now) > 0) return "PRESS RIGHT: FORGET";
  return int32_t(noticeUntil - now) > 0 ? notice : "";
}
void companionPair(uint32_t now) {
  releaseKey();
  pin = esp_random() % 1000000;
  windowUntil = now + config::kPairWindowMs;
  replaceAllowed = true;
  codeRequested = true;
  NimBLEDevice::setSecurityPasskey(pin);
}
void companionForgetPrompt(uint32_t now) {
  releaseKey();
  forgetUntil = now + 10000;
}
bool companionConfirmForget(uint32_t now) {
  if (!forgetUntil || int32_t(forgetUntil - now) <= 0) return false;
  forgetUntil = 0;
  releaseKey();
  authenticated = false;
  if (connected) server->disconnect(connection);
  // Persist only this project's owner record; do not erase Wi-Fi/OTA settings.
  preferences.remove("owner");
  portENTER_CRITICAL(&ownerLock);
  hasOwner = false;
  memset(&owner, 0, sizeof(owner));
  portEXIT_CRITICAL(&ownerLock);
  NimBLEDevice::deleteAllBonds();
  decoder.reset();
  data.weatherValid = false;
  companionPair(now);
  show("OWNER RESET", now);
  return true;
}
void companionPhoto(uint32_t now) {
  if (!companionHidReady()) {
    photoStatus = "not_connected";
    show("PAIR PHONE FIRST", now);
    return;
  }
  if (keyDown || uint32_t(now - lastPhoto) < 500) return;
  uint8_t volumeUp[] = {0xe9, 0x00};
  input->setValue(volumeUp, 2);
  input->notify();
  keyDown = true;
  releaseAt = now + 90;
  lastPhoto = now;
  photoStatus = "sent_volume_up";  // Bluetooth page animates the camera icon.
}
void companionSuspend(bool value) {
  if (value) releaseKey();
  suspended = value;
}
void companionBegin() {
  frames = xQueueCreate(16, sizeof(Frame));
  configASSERT(frames);
  preferences.begin("keychain_ble", false);
  if (preferences.getBytesLength("owner") == sizeof(owner)) {
    preferences.getBytes("owner", &owner, sizeof(owner));
    hasOwner = true;
  }
  NimBLEDevice::init(companion::kName);
  // v0.4.7: +9 dBm (default is lower) to help the small C3 antenna.
  NimBLEDevice::setPower(ESP_PWR_LVL_P9, ESP_BLE_PWR_TYPE_DEFAULT);
  NimBLEDevice::setPower(ESP_PWR_LVL_P9, ESP_BLE_PWR_TYPE_ADV);
  NimBLEDevice::setSecurityAuth(true, true, true);
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_DISPLAY_ONLY);
  NimBLEDevice::setSecurityInitKey(BLE_SM_PAIR_KEY_DIST_ENC |
                                   BLE_SM_PAIR_KEY_DIST_ID);
  NimBLEDevice::setSecurityRespKey(BLE_SM_PAIR_KEY_DIST_ENC |
                                   BLE_SM_PAIR_KEY_DIST_ID);
  server = NimBLEDevice::createServer();
  server->setCallbacks(new ServerCallbacks());
  // Consumer Control: one 16-bit usage, E9=Volume Increment, zero=release.
  static uint8_t reportMap[] = {0x05, 0x0c, 0x09, 0x01, 0xa1, 0x01, 0x85,
                                0x01, 0x15, 0x00, 0x26, 0xff, 0x03, 0x19,
                                0x00, 0x2a, 0xff, 0x03, 0x75, 0x10, 0x95,
                                0x01, 0x81, 0x00, 0xc0};
  auto hid = server->createService(uint16_t(0x1812));
  auto info =
      hid->createCharacteristic(uint16_t(0x2a4a), NIMBLE_PROPERTY::READ);
  uint8_t hidInfo[] = {0x11, 0x01, 0x00, 0x02};
  info->setValue(hidInfo, 4);
  auto map = hid->createCharacteristic(uint16_t(0x2a4b), NIMBLE_PROPERTY::READ);
  map->setValue(reportMap, sizeof(reportMap));
  auto control = hid->createCharacteristic(
      uint16_t(0x2a4c), NIMBLE_PROPERTY::WRITE_NR | NIMBLE_PROPERTY::WRITE_ENC);
  (void)control;
  auto mode = hid->createCharacteristic(
      uint16_t(0x2a4e), NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::WRITE_NR |
                            NIMBLE_PROPERTY::WRITE_ENC);
  uint8_t reportMode = 1;
  mode->setValue(&reportMode, 1);
  input = hid->createCharacteristic(
      uint16_t(0x2a4d), NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY |
                            NIMBLE_PROPERTY::READ_ENC |
                            NIMBLE_PROPERTY::READ_AUTHEN);
  auto ref = input->createDescriptor(
      uint16_t(0x2908), NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::READ_ENC);
  uint8_t reference[] = {1, 1};
  ref->setValue(reference, 2);
  input->setCallbacks(new ReportCallbacks());
  uint8_t released[2] = {0};
  input->setValue(released, 2);
  auto device = server->createService(uint16_t(0x180a));
  device->createCharacteristic(uint16_t(0x2a29), NIMBLE_PROPERTY::READ)
      ->setValue("DIY");
  device->createCharacteristic(uint16_t(0x2a26), NIMBLE_PROPERTY::READ)
      ->setValue(companion::kVersion);
  // PnP uses the actual Espressif USB vendor/product of this C3 board.
  uint8_t pnp[] = {2, 0x3a, 0x30, 0x01, 0x10, 0x00, 0x03};
  device->createCharacteristic(uint16_t(0x2a50), NIMBLE_PROPERTY::READ)
      ->setValue(pnp, sizeof(pnp));
  auto service = server->createService(uuidService);
  auto rx = service->createCharacteristic(
      "6d6b0010-7b1e-4d31-9a7f-8e4ad0a4a101",
      NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_ENC |
          NIMBLE_PROPERTY::WRITE_AUTHEN);
  rx->setCallbacks(new ReceiveCallbacks());
  status = service->createCharacteristic(
      "6d6b0011-7b1e-4d31-9a7f-8e4ad0a4a101",
      NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY |
          NIMBLE_PROPERTY::READ_ENC | NIMBLE_PROPERTY::READ_AUTHEN);
  hid->start();
  device->start();
  service->start();
  auto adv = NimBLEDevice::getAdvertising();
  adv->setAppearance(0x03c0);
  adv->addServiceUUID(uint16_t(0x1812));
  adv->addServiceUUID(uuidService);
  adv->setScanResponse(true);
  adv->setName(companion::kName);
  adv->setMinPreferred(12);
  adv->setMaxPreferred(24);
  companionPair(millis());
  replaceAllowed = false;  // Boot window: first owner only, no replacement.
  codeRequested = false;   // Boot window never hides the camera page.
  adv->start();
  Serial.printf("BLE address: %s\n",
                NimBLEDevice::getAddress().toString().c_str());
  Serial.println(
      "BLE: Mini Key C3 HID + sync GATT ready; GPIO7 photo; hold 3s for code; "
      "no audio");
}
void companionPoll(uint32_t now) {
  if (disconnected.exchange(false)) {
    releaseKey();
    decoder.reset();
    xQueueReset(frames);
    Serial.println(
        "BLE: disconnected; clock/cache retained; no queued shutter");
  }
  if (needPin.exchange(false))
    Serial.println("BLE: enter the six-digit OLED code on iPhone");
  if (keyDown && int32_t(now - releaseAt) >= 0) releaseKey();
  Frame f;
  for (int count = 0; count < 4 && xQueueReceive(frames, &f, 0) == pdTRUE;
       count++) {
    if (f.connection != connection || f.generation != generation ||
        !authenticated || suspended)
      continue;
    auto r = decoder.receive(data, f.bytes, f.size, monotonic());
    if (r.complete && r.code == 0 && (r.type == 1 || r.type == 2)) {
      syncPage = r.type;
      codeRequested = false;  // BLE sync done: back to the camera page.
    }
    if (r.complete) {
      uint8_t ack[] = {
          1,      0x80,  uint8_t(r.request), uint8_t(r.request >> 8), 0, 1, 2,
          r.type, r.code};
      status->setValue(ack, sizeof(ack));
      status->notify();
    }
  }
}
uint8_t companionSetTime(uint64_t utc, int offset) {
  if (suspended) return 3;
  auto result = companion::Decoder::time(data, utc, offset, monotonic());
  if (!result) {
    syncPage = 1;
    autoSyncRemember(offset);  // the browser's timezone becomes the saved one
    Serial.println("SYNC: time committed from web");
  }
  return result;
}
// v0.5.0 automatic Wi-Fi refresh: same validation, but no page jump.
// Called from the Arduino loop only (same context as BLE/web commits).
uint8_t companionAutoTime(uint64_t utc, int offset) {
  if (suspended) return 3;
  return companion::Decoder::time(data, utc, offset, monotonic());
}
uint8_t companionAutoWeather(int t, int h, int c, uint32_t o, uint32_t e,
                             const char* city) {
  if (suspended) return 3;
  return companion::Decoder::weather(data, t, h, c, o, e, city, monotonic());
}
uint64_t companionUtcNow() { return data.utc(monotonic()); }
uint8_t companionSetWeather(int t, int h, int c, uint32_t o, uint32_t e,
                            const char* city) {
  if (suspended) return 3;
  auto result =
      companion::Decoder::weather(data, t, h, c, o, e, city, monotonic());
  if (!result) {
    syncPage = 2;
    Serial.println("SYNC: weather committed from web");
  }
  return result;
}
