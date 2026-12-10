#pragma once
#include <Adafruit_SSD1306.h>
#include "app.h"

class Display {
 public:
  Display();
  bool begin();
  void update(const keychain::App& app, uint32_t now, uint64_t uptimeMs);
  bool ready() const { return ready_; }
 private:
  void drawPet(const keychain::App& app, uint32_t now);
  void drawBluetooth(uint32_t now);
  void drawSyncAccess();
  void centered(const char* value, int16_t y, uint8_t size = 1);
  Adafruit_SSD1306 oled_;
  bool ready_ = false, powerOn_ = true, dimmed_ = false;
  uint32_t lastFrame_ = 0;
  bool wifiNoticeShown_ = false;
  uint32_t wifiNoticeAt_ = 0;
};
