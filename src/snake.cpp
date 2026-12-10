#include "snake.h"

namespace keychain {
bool Snake::occupied(Cell cell, uint16_t count) const {
  for (uint16_t i = 0; i < count; ++i)
    if (cells_[i].x == cell.x && cells_[i].y == cell.y) return true;
  return false;
}
void Snake::reset(uint32_t now) {
  state_ = State::Ready;
  length_ = 4;
  score_ = 0;
  queued_ = 0;
  lastStep_ = now;
  direction_ = Direction::Right;
  random_ ^= now;
  for (uint8_t i = 0; i < length_; ++i)
    cells_[i] = {uint8_t(kColumns / 2 - i), uint8_t(kRows / 2)};
  placeFood();
}
void Snake::start(uint32_t now) {
  reset(now);
  state_ = State::Playing;
}
void Snake::toggle(uint32_t now) {
  if (state_ == State::Playing) state_ = State::Paused;
  else if (state_ == State::Paused) state_ = State::Playing;
  else start(now);
  queued_ = 0;
  lastStep_ = now;
}
void Snake::turn(int8_t relative, uint32_t now) {
  if (state_ == State::Paused) return;
  if (state_ != State::Playing) start(now);
  // One quarter-turn per movement step. Even two fast presses cannot reverse
  // directly into the neck, and a held input never produces another command.
  if (queued_ < 2) turns_[queued_++] = relative;
}
void Snake::tick(uint32_t now, bool blocked) {
  if (blocked || state_ != State::Playing || uint32_t(now - lastStep_) > 1000) {
    lastStep_ = now;
    if (blocked) queued_ = 0;
    return;
  }
  while (state_ == State::Playing && uint32_t(now - lastStep_) >= stepMs()) {
    lastStep_ += stepMs();
    step();
  }
}
void Snake::step() {
  if (queued_) {
    direction_ = static_cast<Direction>((int(direction_) + turns_[0] + 4) % 4);
    turns_[0] = turns_[1];
    --queued_;
  }
  static const int8_t dx[] = {0, 1, 0, -1}, dy[] = {-1, 0, 1, 0};
  const int16_t x = int16_t(cells_[0].x) + dx[uint8_t(direction_)];
  const int16_t y = int16_t(cells_[0].y) + dy[uint8_t(direction_)];
  if (x < 0 || x >= kColumns || y < 0 || y >= kRows) {
    state_ = State::Over;
    return;
  }
  const Cell next = {uint8_t(x), uint8_t(y)};
  const bool grow = next.x == food_.x && next.y == food_.y;
  // Moving into the cell vacated by the tail is legal when not eating.
  if (occupied(next, uint16_t(length_ - (grow ? 0 : 1)))) {
    state_ = State::Over;
    return;
  }
  if (grow && length_ < kCapacity) ++length_;
  for (uint16_t i = length_ - 1; i > 0; --i) cells_[i] = cells_[i - 1];
  cells_[0] = next;
  if (grow) {
    ++score_;
    if (score_ > best_) best_ = score_;
    if (length_ == kCapacity) {
      state_ = State::Won;
      food_ = {255, 255};
    } else placeFood();
  }
}
void Snake::placeFood() {
  random_ = random_ * 1664525u + 1013904223u;
  const uint16_t start = uint16_t((random_ >> 16) % kCapacity);
  // Bounded search still terminates with only one empty cell left.
  for (uint16_t i = 0; i < kCapacity; ++i) {
    const uint16_t index = uint16_t((start + i) % kCapacity);
    const Cell cell = {uint8_t(index % kColumns), uint8_t(index / kColumns)};
    if (!occupied(cell, length_)) { food_ = cell; return; }
  }
  state_ = State::Won;
  food_ = {255, 255};
}
}  // namespace keychain
