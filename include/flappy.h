#pragma once
#include <stdint.h>

namespace keychain {
// Fixed-step, allocation-free game logic, independent of Arduino and the OLED.
class Flappy {
 public:
  enum class State : uint8_t { Ready, Playing, Over };
  struct Pipe { float x; uint8_t gapTop; bool scored; };
  static constexpr uint8_t kBirdX = 24, kBirdW = 8, kBirdH = 6;
  static constexpr uint8_t kPipeW = 12, kGap = 26;
  static constexpr uint8_t kTop = 10, kGround = 59;
  void reset(uint32_t now);
  void flap(uint32_t now);
  void tick(uint32_t now, bool paused = false);
  State state() const { return state_; }
  float birdY() const { return y_; }
  float velocity() const { return velocity_; }
  const Pipe& pipe(uint8_t i) const { return pipes_[i % 2]; }
  uint16_t score() const { return score_; }
  uint16_t best() const { return best_; }
 private:
  void step();
  uint8_t nextGap();
  State state_ = State::Ready;
  float y_ = 29, velocity_ = 0;
  Pipe pipes_[2] = {{128, 20, false}, {196, 20, false}};
  uint16_t score_ = 0, best_ = 0;
  uint32_t lastStep_ = 0, random_ = 1;
};
}  // namespace keychain
