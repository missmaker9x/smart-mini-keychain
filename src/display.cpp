#include "display.h"

#include <Wire.h>
#include <esp_timer.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

#include <initializer_list>

#include "companion.h"
#include "config.h"
#include "auto_sync.h"
#include "network_update.h"

Display::Display()
    : oled_(128, 64, &Wire, -1, 400000, config::kI2cHz) {}
bool Display::begin() {
  uint8_t address = config::kOledAddress;
  if (!address) {
    for (uint8_t candidate : {uint8_t(0x3C), uint8_t(0x3D)}) {
      Wire.beginTransmission(candidate);
      if (Wire.endTransmission() == 0) {
        address = candidate;
        break;
      }
    }
  } else {
    Wire.beginTransmission(address);
    if (Wire.endTransmission() != 0) return false;
  }
  if (!address) return false;
  ready_ = oled_.begin(SSD1306_SWITCHCAPVCC, address, false, false);
  if (!ready_) return false;
  Serial.printf("OLED SSD1306 at 0x%02X\n", address);
  oled_.setRotation(config::kOledRotation);
  oled_.setTextColor(SSD1306_WHITE);
  oled_.setTextWrap(false);
  oled_.clearDisplay();
  centered("MINI KEY", 17, 2);
  centered("OLED + TOUCH", 43);
  oled_.display();
  powerOn_ = true;
  dimmed_ = false;
  return true;
}
void Display::centered(const char* value, int16_t y, uint8_t size) {
  oled_.setTextSize(size);
  int16_t x1, y1;
  uint16_t w, h;
  oled_.getTextBounds(value, 0, y, &x1, &y1, &w, &h);
  oled_.setCursor((128 - int16_t(w)) / 2, y);
  oled_.print(value);
}
// v0.5.0: shown while time/weather are missing or stale. The keychain fetches
// them itself, so the line says what it is doing instead of asking for a code.
void Display::drawSyncAccess() {
  char address[16];
  if (networkSyncAddress(address, sizeof(address))) {
    centered("WIFI OK", 34);
    centered(address, 44);
  } else {
    centered("WIFI NOT CONNECTED", 34);
    centered("CHECK WIFI", 44);
  }
  centered(autoSyncOledState(), 56);
}
// Last page: Bluetooth state, pairing code and photo control.
void Display::drawBluetooth(uint32_t now) {
  char value[24];
  const uint32_t left = companionPairSecondsLeft(now);
  const bool connected = companionConnected();
  const bool pairing = left && (!connected || companionCodeRequested(now));
  const char* state = connected ? "CONNECTED"
                      : pairing ? "PAIRING"
                      : companionOwnerSet() ? "PAIRED" : "UNPAIRED";
  oled_.setTextSize(1);
  oled_.setCursor(0, 0);
  oled_.print(pairing ? "PAIRING" : "BLUETOOTH");
  if (pairing) {
    snprintf(value, sizeof(value), "%lu:%02lu", (unsigned long)(left / 60),
             (unsigned long)(left % 60));
    state = value;
  }
  int16_t x1, y1;
  uint16_t w, h;
  oled_.getTextBounds(state, 0, 0, &x1, &y1, &w, &h);
  oled_.setCursor(128 - int16_t(w), 0);
  oled_.print(state);
  oled_.drawFastHLine(0, 10, 128, SSD1306_WHITE);
  if (pairing) {
    char code[8];
    snprintf(code, sizeof(code), "%06lu", (unsigned long)companionPin());
    centered(code, 15, 2);
    if (connected) {
      centered("SYNC / NEW PAIR CODE", 35);
      centered("PHONE CONNECTED", 45);
    } else {
      centered("SETTINGS > BLUETOOTH", 35);
      centered("PICK MINI KEY C3", 45);
    }
    char address[16];
    if (networkSyncAddress(address, sizeof(address))) {
      snprintf(value, sizeof(value), "WEB %s", address);
      centered(value, 56);
    } else {
      centered("ENTER CODE ON PHONE", 56);
    }
  } else if (connected) {
    // Camera icon (left) + short instructions (right) + reset hint (bottom).
    const uint32_t last = companionLastPhotoMs();
    const bool flash = last && uint32_t(now - last) < 1200;
    oled_.fillRoundRect(14, 15, 14, 6, 2, SSD1306_WHITE);   // top hump
    oled_.drawRoundRect(4, 19, 40, 28, 4, SSD1306_WHITE);   // body
    oled_.drawRoundRect(5, 20, 38, 26, 3, SSD1306_WHITE);
    oled_.fillRect(36, 23, 5, 3, SSD1306_WHITE);            // flash lamp
    oled_.drawCircle(24, 33, 10, SSD1306_WHITE);            // lens ring
    if (flash) {
      oled_.fillCircle(24, 33, 8, SSD1306_WHITE);
      oled_.drawLine(46, 21, 50, 19, SSD1306_WHITE);        // flash rays
      oled_.drawLine(45, 16, 49, 13, SSD1306_WHITE);
      oled_.drawLine(41, 14, 43, 11, SSD1306_WHITE);
    } else {
      oled_.drawCircle(24, 33, 6, SSD1306_WHITE);
      oled_.fillCircle(24, 33, 3, SSD1306_WHITE);
      oled_.drawPixel(21, 30, SSD1306_BLACK);               // glint
    }
    oled_.setTextSize(1);
    const bool ready = companionHidReady();
    oled_.setCursor(54, 16);
    oled_.print(flash ? "SNAP!" : (ready ? "TOUCH TO" : "WAITING"));
    oled_.setCursor(54, 27);
    oled_.print(flash ? "CHECK" : (ready ? "TAKE PHOTO" : "PHONE..."));
    oled_.setCursor(54, 38);
    oled_.print(flash ? "YOUR PHONE" : "OPEN CAMERA");
    oled_.drawFastHLine(0, 51, 128, SSD1306_WHITE);
    centered("RESET: HOLD RIGHT 10S", 55);
  } else if (companionOwnerSet()) {
    centered("1 PHONE PAIRED", 17);
    centered("WAITING FOR OWNER", 29);
    centered("USE ANOTHER PHONE:", 43);
    centered("HOLD LEFT 1S: PAIR", 55);
  } else {
    centered(companion::kName, 17);
    centered("NO PHONE PAIRED", 29);
    centered("HOLD LEFT 1S: PAIR", 43);
    centered("(SHOWS 6-DIGIT CODE)", 55);
  }
}
void Display::drawPet(const keychain::App& app, uint32_t now) {
  const bool blink = now % 4300 < 130;
  const int8_t gaze = int8_t((now / 1800) % 3) * 3 - 3;
  const uint8_t mood = app.mood();
  for (int16_t x : {int16_t(27 + gaze), int16_t(77 + gaze)}) {
    if (blink) {
      oled_.fillRoundRect(x, 28, 25, 4, 2, SSD1306_WHITE);
    } else if (mood == 1) {  // Happy closed eyes.
      oled_.drawLine(x, 28, x + 12, 19, SSD1306_WHITE);
      oled_.drawLine(x + 12, 19, x + 24, 28, SSD1306_WHITE);
      oled_.drawLine(x, 29, x + 12, 20, SSD1306_WHITE);
      oled_.drawLine(x + 12, 20, x + 24, 29, SSD1306_WHITE);
    } else {
      const uint8_t height = mood == 2 ? 12 : (mood == 3 ? 34 : 27);
      oled_.fillRoundRect(x, 31 - height / 2, 25, height, 7, SSD1306_WHITE);
      if (mood == 3) oled_.fillCircle(x + 13, 30, 5, SSD1306_BLACK);
    }
  }
  static const char* const names[] = {"HELLO!", "HAPPY", "CHILL", "WOW!"};
  centered(names[mood], 53);
}
void Display::update(const keychain::App& app, uint32_t now,
                     uint64_t uptimeMs) {
  if (!ready_) return;
  if (powerOn_ != app.displayOn()) {
    powerOn_ = app.displayOn();
    oled_.ssd1306_command(powerOn_ ? SSD1306_DISPLAYON : SSD1306_DISPLAYOFF);
  }
  if (!powerOn_) return;
  if (dimmed_ != app.dimmed()) {
    dimmed_ = app.dimmed();
    oled_.dim(dimmed_);
  }
  if (uint32_t(now - lastFrame_) < config::kFrameMs) return;
  lastFrame_ = now;
  oled_.clearDisplay();
  char value[32];
  switch (app.screen()) {
    case keychain::Screen::Pet:
      drawPet(app, now);
      break;
    case keychain::Screen::Uptime: {
      centered("UPTIME / NO AUDIO", 2);
      const uint64_t seconds = uptimeMs / 1000;
      snprintf(value, sizeof(value), "%02u:%02u:%02u",
               unsigned((seconds / 3600) % 24), unsigned((seconds / 60) % 60),
               unsigned(seconds % 60));
      centered(value, 24, 2);
      snprintf(value, sizeof(value), "DAY %lu / TOUCH: PET",
               (unsigned long)(seconds / 86400));
      centered(value, 53);
      break;
    }
    case keychain::Screen::Clock: {
      const auto& d = companionData();
      centered(companionConnected() ? "CLOCK / BLE ON" : "CLOCK / BLE OFF", 2);
      if (d.timeValid) {
        int64_t local = int64_t(d.utc(esp_timer_get_time() / 1000)) +
                        int64_t(d.offset) * 60;
        snprintf(value, sizeof(value), "%02u:%02u:%02u",
                 unsigned((local / 3600) % 24), unsigned((local / 60) % 60),
                 unsigned(local % 60));
        centered(value, 24, 2);
        snprintf(value, sizeof(value), "UTC%c%02d:%02d",
                 d.offset < 0 ? '-' : '+', abs(d.offset) / 60,
                 abs(d.offset) % 60);
        centered(value, 53);
      } else {
        centered("--:--:--", 15, 2);
        drawSyncAccess();
      }
      break;
    }
    case keychain::Screen::Weather: {
      const auto& d = companionData();
      const bool needsSync = d.stale(esp_timer_get_time() / 1000);
      const uint32_t autoAt = autoSyncWeatherAt();
      centered(d.weatherValid && needsSync ? "WEATHER / STALE"
               : autoAt                    ? "WEATHER / AUTO"
                                           : "WEATHER / PHONE", 2);
      if (d.weatherValid) {
        snprintf(value, sizeof(value), "%s%d.%d C",
                 d.temperature < 0 ? "-" : "", abs(d.temperature) / 10,
                 abs(d.temperature) % 10);
        centered(value, needsSync ? 15 : 19, 2);
        if (needsSync) {
          drawSyncAccess();
        } else {
          centered(d.city, 40);
          if (autoAt) {
            const int64_t local = int64_t(autoAt) + int64_t(d.offset) * 60;
            snprintf(value, sizeof(value), "CAP NHAT %02u:%02u",
                     unsigned((local / 3600) % 24), unsigned((local / 60) % 60));
            centered(value, 55);
          } else {
            centered("SYNCED / OPEN-METEO", 55);
          }
        }
      } else {
        centered("NO WEATHER YET", 20);
        drawSyncAccess();
      }
      break;
    }
    case keychain::Screen::Game: {
      const auto& game = app.game();
      using Game = keychain::Flappy;
      if (game.state() == Game::State::Ready) {
        centered("FLAPPY KEY", 4, 2);
        oled_.fillRoundRect(55, 26, 13, 10, 3, SSD1306_WHITE);
        oled_.fillTriangle(68, 28, 73, 31, 68, 33, SSD1306_WHITE);
        oled_.drawPixel(64, 28, SSD1306_BLACK);
        centered("HOLD LEFT 2S: START", 43);
        centered("LEFT BUTTON: NEXT", 55);
      } else if (game.state() == Game::State::Over) {
        centered("GAME OVER", 5, 2);
        snprintf(value, sizeof(value), "SCORE %u / BEST %u",
                 unsigned(game.score()), unsigned(game.best()));
        centered(value, 29);
        centered("HOLD LEFT 2S: RETRY", 44);
        centered("RIGHT PREV/LEFT NEXT", 56);
      } else {
        for (uint8_t i = 0; i < 2; ++i) {
          const auto& pipe = game.pipe(i);
          const int16_t x = int16_t(pipe.x);
          const int16_t bottom = pipe.gapTop + Game::kGap;
          oled_.drawRect(x, Game::kTop, Game::kPipeW,
                         pipe.gapTop - Game::kTop, SSD1306_WHITE);
          oled_.fillRect(x - 2, pipe.gapTop - 3, Game::kPipeW + 4, 3,
                         SSD1306_WHITE);
          oled_.drawRect(x, bottom, Game::kPipeW,
                         Game::kGround - bottom, SSD1306_WHITE);
          oled_.fillRect(x - 2, bottom, Game::kPipeW + 4, 3, SSD1306_WHITE);
        }
        const int16_t y = int16_t(game.birdY());
        oled_.fillRoundRect(Game::kBirdX, y, Game::kBirdW, Game::kBirdH,
                            2, SSD1306_WHITE);
        oled_.drawPixel(Game::kBirdX + 5, y + 1, SSD1306_BLACK);
        oled_.drawFastHLine(Game::kBirdX - 2, y + 3, 4, SSD1306_WHITE);
        oled_.drawFastHLine(0, Game::kGround, 128, SSD1306_WHITE);
        for (int16_t x = -8; x < 128; x += 8)
          oled_.drawPixel(x + int16_t((now / 80) % 8), 62, SSD1306_WHITE);
        oled_.fillRect(0, 0, 128, Game::kTop, SSD1306_BLACK);
        oled_.setTextSize(1);
        oled_.setCursor(2, 0);
        oled_.print("FLAPPY");
        snprintf(value, sizeof(value), "%u", unsigned(game.score()));
        centered(value, 0);
      }
      break;
    }
    case keychain::Screen::Snake: {
      const auto& snake = app.snake();
      using Snake = keychain::Snake;
      if (snake.state() == Snake::State::Ready) {
        centered("SNAKE", 0, 2);
        for (int16_t x = 42; x < 74; x += 5)
          oled_.fillRoundRect(x, 21, 4, 5, 1, SSD1306_WHITE);
        oled_.fillRect(72, 16, 5, 9, SSD1306_WHITE);
        oled_.drawPixel(75, 17, SSD1306_BLACK);
        oled_.fillCircle(87, 21, 2, SSD1306_WHITE);
        centered("RIGHT PREV/LEFT NEXT", 33);
        centered("HOLD LEFT 2S: START", 44);
        centered("HOLD RIGHT 2S: EXIT", 55);
      } else if (snake.state() != Snake::State::Playing) {
        centered(snake.state() == Snake::State::Paused ? "PAUSED" :
                 snake.state() == Snake::State::Won ? "YOU WIN!" : "GAME OVER", 4, 2);
        snprintf(value, sizeof(value), "SCORE %u / BEST %u",
                 unsigned(snake.score()), unsigned(snake.best()));
        centered(value, 28);
        centered(snake.state() == Snake::State::Paused ? "TOUCH: RESUME" : "HOLD LEFT 2S: RETRY", 43);
        centered("HOLD RIGHT 2S: EXIT", 55);
      } else {
        oled_.drawRect(3, 11, 122, 50, SSD1306_WHITE);
        for (uint16_t i = 0; i < snake.length(); ++i) {
          const auto cell = snake.body(i);
          oled_.fillRect(4 + cell.x * Snake::kCell, 12 + cell.y * Snake::kCell,
                         i ? 3 : 4, i ? 3 : 4, SSD1306_WHITE);
        }
        const auto head = snake.body(0);
        const int16_t x = 4 + head.x * Snake::kCell, y = 12 + head.y * Snake::kCell;
        switch (snake.direction()) {
          case Snake::Direction::Up: oled_.drawPixel(x+1,y,SSD1306_BLACK); oled_.drawPixel(x+3,y,SSD1306_BLACK); break;
          case Snake::Direction::Right: oled_.drawPixel(x+3,y+1,SSD1306_BLACK); oled_.drawPixel(x+3,y+3,SSD1306_BLACK); break;
          case Snake::Direction::Down: oled_.drawPixel(x+1,y+3,SSD1306_BLACK); oled_.drawPixel(x+3,y+3,SSD1306_BLACK); break;
          case Snake::Direction::Left: oled_.drawPixel(x,y+1,SSD1306_BLACK); oled_.drawPixel(x,y+3,SSD1306_BLACK); break;
        }
        const auto food = snake.food();
        oled_.fillCircle(5 + food.x * Snake::kCell, 13 + food.y * Snake::kCell, 1, SSD1306_WHITE);
        oled_.setTextSize(1); oled_.setCursor(1, 0); oled_.print("SNAKE");
        snprintf(value, sizeof(value), "%u", unsigned(snake.score())); centered(value, 0);
        snprintf(value, sizeof(value), "B%u", unsigned(snake.best()));
        oled_.setCursor(128 - strlen(value) * 6, 0); oled_.print(value);
      }
      break;
    }
    case keychain::Screen::Bluetooth:
      drawBluetooth(now);
      break;
    case keychain::Screen::Timer:
      centered(app.finished()
                   ? "TIME UP!"
                   : (app.running() ? "TIMER RUNNING" : "TIMER / TOUCH: +"),
               2);
      if (app.finished() && (now / 400) % 2 == 0) {
        oled_.fillRoundRect(8, 17, 112, 29, 5, SSD1306_WHITE);
        oled_.setTextColor(SSD1306_BLACK);
        centered("DONE", 24, 2);
        oled_.setTextColor(SSD1306_WHITE);
      } else {
        const uint32_t seconds = app.remainingSeconds(now);
        snprintf(value, sizeof(value), "%02lu:%02lu",
                 (unsigned long)(seconds / 60), (unsigned long)(seconds % 60));
        centered(value, 24, 2);
      }
      centered(app.finished()
                   ? "TOUCH TO ACK"
                   : (app.running() ? "HOLD LEFT 1S: CANCEL" : "HOLD LEFT 1S: START"),
               53);
      break;
  }
  // A running timer remains identifiable while viewing another screen.
  if (app.running() && app.screen() != keychain::Screen::Timer)
    oled_.fillCircle(123, 4, 2, SSD1306_WHITE);
  const char* notice = companionNotice(now);
  char wifiAddress[16];
  const bool wifiConnected = networkSyncAddress(wifiAddress, sizeof(wifiAddress));
  if (wifiConnected && !wifiNoticeShown_) {
    wifiNoticeShown_ = true;
    wifiNoticeAt_ = now;
  }
  if (*notice) {
    oled_.clearDisplay();
    centered("BLUETOOTH", 4);
    centered(notice, 24);
    centered(companionConnected() ? "PHONE CONNECTED" : "PHONE NOT CONNECTED", 46);
  } else if (wifiConnected && wifiNoticeShown_ &&
             uint32_t(now - wifiNoticeAt_) < 3000) {
    oled_.clearDisplay();
    centered("WIFI CONNECTED", 16);
    centered(wifiAddress, 32);
    centered("READY TO SYNC / OTA", 48);
  }
  oled_.display();
}
