#include <Arduino.h>
#include <Wire.h>

#include <initializer_list>

#include "app.h"
#include "auto_sync.h"
#include "companion.h"
#include "config.h"
#include "display.h"
#include "input.h"
#include "network_update.h"
#include "web_sync.h"

namespace {
keychain::App app;
Display display;
DebouncedInput button(config::kDebounceMs), touch(config::kDebounceMs),
    photo(config::kDebounceMs);
uint32_t bootAt = 0, lastLoop = 0, lastDisplayTry = 0;
uint64_t uptimeMs = 0;
uint32_t lastStatus = 0;
bool previousStartedInGame = false;
void scanI2c() {
  Serial.printf("I2C OLED probe: SDA=%u (level=%d), SCL=%u (level=%d)\n",
                unsigned(config::kSda), digitalRead(config::kSda),
                unsigned(config::kScl), digitalRead(config::kScl));
  for (uint8_t address : {uint8_t(0x3C), uint8_t(0x3D)}) {
    Serial.printf("  probing 0x%02X...\n", address);
    Wire.beginTransmission(address);
    const uint32_t start = millis();
    const uint8_t error = Wire.endTransmission();
    Serial.printf("  0x%02X: code=%u (%lu ms)\n", address, unsigned(error),
                  (unsigned long)(millis() - start));
  }
}
}  // namespace
void setup() {
  Serial.begin(
      115200);  // Do not wait for a USB host: standalone boot must work.
  pinMode(config::kButton, INPUT_PULLUP);
  pinMode(config::kTouch, INPUT);
  // Reserved audio pins are intentionally not driven.
  pinMode(config::kPhotoButton, INPUT_PULLUP);
  pinMode(10, INPUT);
  const bool busReady = Wire.begin(config::kSda, config::kScl, config::kI2cHz);
  Wire.setTimeOut(20);
  Serial.printf("\nMini Key v%s — C3 / Snake / BLE HID / no audio\n", companion::kVersion);
  Serial.printf("I2C init: %s\n", busReady ? "OK" : "FAILED");
  if (busReady) scanI2c();
  if (!display.begin())
    Serial.println("OLED not found; retry every 2s. Check 3V3 / SDA4 / SCL5.");
  bootAt = lastLoop = lastDisplayTry = millis();
  app.begin(bootAt);
  companionBegin();
  webSyncBegin();
  networkUpdateBegin();
  autoSyncBegin();
}
void loop() {
  const uint32_t now = millis();
  uptimeMs += uint32_t(now - lastLoop);
  lastLoop = now;
  companionPoll(now);
  const InputEvent shutter =
      photo.update(digitalRead(config::kPhotoButton) == LOW, now);
  if (shutter.pressed) {
    previousStartedInGame = app.screen() == keychain::Screen::Game ||
                            app.screen() == keychain::Screen::Snake;
    app.previousDown(now);
  }
  if (shutter.released) {
    const bool confirmedForget = !previousStartedInGame && shutter.heldMs < config::kHoldMs &&
                                 companionConfirmForget(now);
    if (!confirmedForget && !app.previousRelease(shutter.heldMs, now)) {
      if (shutter.heldMs >= 10000)
        companionForgetPrompt(now);
      else if (shutter.heldMs >= 3000) {
        companionPair(now);
        app.showBluetooth(now);
      }
    }
    Serial.printf("PREVIOUS: GPIO7 %lu ms; screen=%u\n",
                  (unsigned long)shutter.heldMs, unsigned(app.screen()));
  }
  static char command[32] = {0};
  static size_t commandLength = 0;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      command[commandLength] = 0;
      if (!strcmp(command, "pair")) {
        companionPair(now);
        Serial.printf("SYNC CODE: %06lu\n", (unsigned long)companionPin());
        app.showBluetooth(now);
      }
      commandLength = 0;
    } else if (commandLength < sizeof(command) - 1)
      command[commandLength++] = c;
  }
  const bool wasFinished = app.finished();
  // A wake press no longer hides the pairing code (v0.4.7): the code lives
  // on the Bluetooth page until pairing completes or the window ends.
  const uint8_t bleEvents = companionTakeEvents();
  if (bleEvents) {
    app.showBluetooth(now);
    if (bleEvents & kEventRejected)
      Serial.println(companionOwnerSet()
                         ? "BLE: rejected a non-owner device (owner already set)"
                         : "BLE: rejected a device (pairing window closed)");
    if (bleEvents & kEventPaired) Serial.println("BLE: paired/authenticated owner");
  }
  app.tick(now, *companionNotice(now));
  if (!wasFinished && app.finished())
    Serial.println("TIMER: TIME UP (visual only)");
  const InputEvent key =
      button.update(digitalRead(config::kButton) == LOW, now);
  if (key.pressed) {
    app.buttonDown(now);
  }
  if (key.released) {
    app.buttonRelease(key.heldMs, now);
    Serial.printf("BUTTON: %lu ms; screen=%u; timer=%s\n",
                  (unsigned long)key.heldMs, unsigned(app.screen()),
                  app.running() ? "running" : "idle");
  }
  // Do not feed startup calibration levels into the touch event detector.
  if (uint32_t(now - bootAt) >= config::kTouchStartupMs) {
    const InputEvent finger =
        touch.update(digitalRead(config::kTouch) == HIGH, now);
    if (finger.pressed) {
      app.touch(now);
      Serial.printf("TOUCH: mood=%u; preset=%u min\n", unsigned(app.mood()),
                    unsigned(app.presetMinutes()));
    }
  }
  if (!display.ready() && uint32_t(now - lastDisplayTry) >= 2000) {
    lastDisplayTry = now;
    display.begin();
  }
  switch (app.takeBluetoothAction()) {
    case keychain::BluetoothAction::Pair:
      companionPair(now);
      Serial.println("BLE: pairing window opened from the Bluetooth page");
      break;
    case keychain::BluetoothAction::Photo:
      companionPhoto(now);
      break;
    case keychain::BluetoothAction::None:
      break;
  }
  display.update(app, now, uptimeMs);
  networkUpdatePoll();
  autoSyncPoll(now);
  webSyncPoll();
  const uint8_t syncPage = companionTakeSyncPage();
  if (syncPage)
    app.showSync(
        syncPage == 1 ? keychain::Screen::Clock : keychain::Screen::Weather,
        now);
  if (uint32_t(now - lastStatus) >= 5000) {
    lastStatus = now;
    Serial.printf("STATUS: OLED=%s; SDA=%d; SCL=%d; touch=%d; uptime=%lus; screen=%u\n",
                  display.ready() ? "ready" : "not found",
                  digitalRead(config::kSda), digitalRead(config::kScl),
                  digitalRead(config::kTouch),
                  (unsigned long)(uptimeMs / 1000), unsigned(app.screen()));
  }
  delay(1);  // Yield to USB/RTOS; no animation or timer waits.
}
