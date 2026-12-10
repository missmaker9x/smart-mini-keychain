#pragma once
#include <stdint.h>
#include "flappy.h"
#include "snake.h"

namespace keychain {
// Values are logged over Serial; Bluetooth keeps its old number (8).
// Page order (see app.cpp): Pet, Uptime, ..., Snake, Bluetooth (last).
enum class Screen : uint8_t { Pet, Uptime, Timer, Clock, Weather, Game, Snake, Bluetooth = 8 };
enum class BluetoothAction : uint8_t { None, Pair, Photo };
enum class ButtonAction : uint8_t { Short, Hold, Home };

class App {
 public:
  void begin(uint32_t now);
  void tick(uint32_t now, bool displayBlocked = false);
  void touch(uint32_t now);
  void wake(uint32_t now) { interact(now); }
  void showSync(Screen page, uint32_t now) {
    lastActivity_ = now;
    displayOn_ = true;
    if (!finished_ && screen_ != Screen::Game && screen_ != Screen::Snake &&
        screen_ != Screen::Bluetooth)
      screen_ = page;
  }
  // BLE pairing/passkey events wake the OLED and open the Bluetooth page,
  // except over a game or an expired timer, which only wake the screen.
  void showBluetooth(uint32_t now) {
    lastActivity_ = now;
    displayOn_ = true;
    if (!finished_ && screen_ != Screen::Game && screen_ != Screen::Snake)
      screen_ = Screen::Bluetooth;
  }
  BluetoothAction takeBluetoothAction() {
    const BluetoothAction action = bluetoothAction_;
    bluetoothAction_ = BluetoothAction::None;
    return action;
  }
  void buttonDown(uint32_t now);
  void buttonRelease(uint32_t heldMs, uint32_t now);
  void previousDown(uint32_t now);
  // False only for a long non-game gesture delegated to BLE pairing controls.
  bool previousRelease(uint32_t heldMs, uint32_t now);
  Screen screen() const { return screen_; }
  const Flappy& game() const { return game_; }
  const Snake& snake() const { return snake_; }
  uint8_t mood() const { return mood_; }
  uint8_t presetMinutes() const;
  uint32_t remainingSeconds(uint32_t now) const;
  bool running() const { return running_; }
  bool finished() const { return finished_; }
  bool displayOn() const { return displayOn_; }
  bool dimmed() const { return false; }  // No dim stage since v0.4.7.
  uint32_t lastActivity() const { return lastActivity_; }
  static ButtonAction classifyButton(uint32_t heldMs);

 private:
  bool interact(uint32_t now);
  void navigate(bool forward, uint32_t now);
  Flappy game_;
  Snake snake_;
  Screen screen_ = Screen::Pet;
  uint8_t mood_ = 0, preset_ = 0;
  uint32_t startedAt_ = 0, durationMs_ = 0, lastActivity_ = 0;
  bool running_ = false, finished_ = false, displayOn_ = true;
  bool consumeButtonRelease_ = false;
  BluetoothAction bluetoothAction_ = BluetoothAction::None;
  bool snakeButtonSequence_ = false, displayBlocked_ = false;
  bool gameStartSequence_ = false;
  bool snakeSteeringSequence_ = false;
  Screen previousScreen_ = Screen::Pet;
  bool previousGameSequence_ = false, previousSteeringSequence_ = false;
  bool consumePreviousRelease_ = false;
};
}  // namespace keychain
