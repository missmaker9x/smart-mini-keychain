#include "app.h"

#include "config.h"

namespace keychain {
static constexpr uint8_t kMinutes[] = {1, 3, 5};
void App::begin(uint32_t now) { lastActivity_ = now; }
static constexpr Screen kPages[] = {
    Screen::Pet,     Screen::Uptime, Screen::Timer, Screen::Clock,
    Screen::Weather, Screen::Game,   Screen::Snake, Screen::Bluetooth};
static constexpr uint8_t kPageCount = sizeof(kPages) / sizeof(kPages[0]);
void App::navigate(bool forward, uint32_t now) {
  uint8_t index = 0;
  while (index < kPageCount && kPages[index] != screen_) ++index;
  index = uint8_t((index + (forward ? 1 : kPageCount - 1)) % kPageCount);
  screen_ = kPages[index];
  if (screen_ == Screen::Game) game_.reset(now);
  if (screen_ == Screen::Snake) snake_.reset(now);
}
uint8_t App::presetMinutes() const { return kMinutes[preset_]; }
ButtonAction App::classifyButton(uint32_t heldMs) {
  if (heldMs >= config::kHomeHoldMs) return ButtonAction::Home;
  if (heldMs >= config::kHoldMs) return ButtonAction::Hold;
  return ButtonAction::Short;
}
void App::tick(uint32_t now, bool displayBlocked) {
  displayBlocked_ = displayBlocked;
  // Every page, games included, sleeps after 30 s without a button/touch.
  // A sleeping screen pauses the games so nothing happens unseen.
  game_.tick(now, screen_ != Screen::Game || displayBlocked || !displayOn_);
  snake_.tick(now, screen_ != Screen::Snake || displayBlocked || !displayOn_);
  if (running_ && uint32_t(now - startedAt_) >= durationMs_) {
    running_ = false;
    finished_ = true;
    screen_ = Screen::Timer;
    displayOn_ = true;
    lastActivity_ = now;
  }
  const uint32_t idle = uint32_t(now - lastActivity_);
  // Finished timer remains visible for 30 s, then sleeps like other screens.
  displayOn_ = idle < config::kDisplayOffMs;
}
bool App::interact(uint32_t now) {
  const bool consume = !displayOn_ || finished_;
  lastActivity_ = now;
  displayOn_ = true;
  if (finished_) finished_ = false;
  return consume;
}
void App::touch(uint32_t now) {
  if (interact(now)) return;
  if (screen_ == Screen::Bluetooth) {
    if (!displayBlocked_) bluetoothAction_ = BluetoothAction::Photo;
  } else if (screen_ == Screen::Snake) {
    if (!displayBlocked_ && (snake_.state() == Snake::State::Playing ||
                            snake_.state() == Snake::State::Paused))
      snake_.toggle(now);
  } else if (screen_ == Screen::Game) {
    if (!displayBlocked_ && game_.state() == Flappy::State::Playing)
      game_.flap(now);
  } else if (screen_ == Screen::Timer && !running_) {
    preset_ = (preset_ + 1) % 3;
  } else {
    mood_ = (mood_ + 1) % 4;
    // Touch from uptime opens the companion; a running timer keeps its screen.
    if (screen_ == Screen::Uptime || screen_ == Screen::Clock ||
        screen_ == Screen::Weather)
      screen_ = Screen::Pet;
  }
}
void App::buttonDown(uint32_t now) {
  snakeButtonSequence_ = screen_ == Screen::Snake;
  snakeSteeringSequence_ = snakeButtonSequence_ && snake_.state() == Snake::State::Playing;
  consumeButtonRelease_ = interact(now);
  gameStartSequence_ = !consumeButtonRelease_ && !displayBlocked_ &&
      ((screen_ == Screen::Game && game_.state() != Flappy::State::Playing) ||
       (snakeButtonSequence_ && snake_.state() != Snake::State::Playing &&
        snake_.state() != Snake::State::Paused));
  if (snakeButtonSequence_ && !consumeButtonRelease_ && !displayBlocked_ &&
      snake_.state() == Snake::State::Playing)
    snake_.turnLeft(now);
}
void App::previousDown(uint32_t now) {
  previousScreen_ = screen_;
  previousGameSequence_ = screen_ == Screen::Snake || screen_ == Screen::Game;
  previousSteeringSequence_ = screen_ == Screen::Snake && snake_.state() == Snake::State::Playing;
  consumePreviousRelease_ = interact(now);
  if (!consumePreviousRelease_ && !displayBlocked_ && previousSteeringSequence_)
    snake_.turnRight(now);
}
bool App::previousRelease(uint32_t heldMs, uint32_t now) {
  const bool gameSequence = previousGameSequence_;
  const bool steering = previousSteeringSequence_;
  const bool consumedDown = consumePreviousRelease_;
  previousGameSequence_ = previousSteeringSequence_ = consumePreviousRelease_ = false;
  // A captured game gesture must never act on a timer or BLE prompt that
  // interrupted it. Keep an expired timer visible until a fresh gesture.
  if (screen_ != previousScreen_) return true;
  if (gameSequence && heldMs >= config::kGameExitHoldMs) {
    interact(now);
    screen_ = Screen::Pet;
    return true;
  }
  const bool consumedUp = interact(now);
  if (consumedDown || consumedUp || displayBlocked_) return true;
  if (heldMs < config::kHoldMs) {
    if (!steering) navigate(false, now);
    return true;
  }
  return gameSequence || heldMs < config::kHomeHoldMs;
}
void App::buttonRelease(uint32_t heldMs, uint32_t now) {
  const bool consume = interact(now);
  const bool snakeSequence = snakeButtonSequence_;
  const bool startSequence = gameStartSequence_;
  const bool steeringSequence = snakeSteeringSequence_;
  snakeButtonSequence_ = false;
  gameStartSequence_ = false;
  snakeSteeringSequence_ = false;
  if (consumeButtonRelease_ || consume) {
    consumeButtonRelease_ = false;
    return;
  }
  if (snakeSequence) {
    if (screen_ == Screen::Snake) {
      if (classifyButton(heldMs) == ButtonAction::Home)
        screen_ = Screen::Pet;
      else if (heldMs >= config::kGameStartHoldMs && startSequence && !displayBlocked_)
        snake_.start(now);
      else if (heldMs < config::kHoldMs && !steeringSequence && !displayBlocked_)
        navigate(true, now);
    }
    return;  // A release/hold from Snake must not operate a preempting timer.
  }
  switch (classifyButton(heldMs)) {
    case ButtonAction::Home:
      screen_ = Screen::Pet;  // Timer continues in the background.
      break;
    case ButtonAction::Hold:
      if (screen_ == Screen::Bluetooth) bluetoothAction_ = BluetoothAction::Pair;
      if (screen_ == Screen::Game && !displayBlocked_) {
        if (heldMs >= config::kGameStartHoldMs && startSequence)
          game_.flap(now);
        else if (heldMs < config::kGameStartHoldMs && game_.state() == Flappy::State::Playing)
          game_.reset(now);
      }
      if (screen_ == Screen::Timer) {
        running_ = !running_;
        if (running_) {
          startedAt_ = now;
          durationMs_ = uint32_t(presetMinutes()) * 60000;
        }
      }
      break;
    case ButtonAction::Short:
      navigate(true, now);
      break;
  }
}
uint32_t App::remainingSeconds(uint32_t now) const {
  if (finished_) return 0;
  if (!running_) return uint32_t(presetMinutes()) * 60;
  const uint32_t elapsed = uint32_t(now - startedAt_);
  return elapsed >= durationMs_ ? 0 : (durationMs_ - elapsed + 999) / 1000;
}
}  // namespace keychain
