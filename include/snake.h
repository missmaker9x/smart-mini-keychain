#pragma once
#include <stdint.h>

namespace keychain {
class Snake {
 public:
  enum class State : uint8_t { Ready, Playing, Paused, Over, Won };
  enum class Direction : uint8_t { Up, Right, Down, Left };
  struct Cell { uint8_t x, y; };
  static constexpr uint8_t kColumns = 30, kRows = 12, kCell = 4;
  static constexpr uint16_t kCapacity = uint16_t(kColumns) * kRows;
  void reset(uint32_t now);
  void start(uint32_t now);
  void toggle(uint32_t now);
  void turnLeft(uint32_t now) { turn(-1, now); }
  void turnRight(uint32_t now) { turn(1, now); }
  void tick(uint32_t now, bool blocked = false);
  State state() const { return state_; }
  Direction direction() const { return direction_; }
  uint16_t length() const { return length_; }
  Cell body(uint16_t index) const { return cells_[index < length_ ? index : 0]; }
  Cell food() const { return food_; }
  uint16_t score() const { return score_; }
  uint16_t best() const { return best_; }
  uint16_t stepMs() const { return uint16_t(180 - (score_ < 20 ? score_ : 20) * 5); }
 private:
  friend struct SnakeTestAccess;
  void turn(int8_t relative, uint32_t now);
  void step();
  void placeFood();
  bool occupied(Cell cell, uint16_t count) const;
  Cell cells_[kCapacity] = {};
  Cell food_ = {22, 6};
  int8_t turns_[2] = {0, 0};
  uint8_t queued_ = 0;
  uint16_t length_ = 4, score_ = 0, best_ = 0;
  uint32_t lastStep_ = 0, random_ = 1;
  Direction direction_ = Direction::Right;
  State state_ = State::Ready;
};
}  // namespace keychain
