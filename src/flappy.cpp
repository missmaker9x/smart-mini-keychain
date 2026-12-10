#include "flappy.h"

namespace keychain {
uint8_t Flappy::nextGap() {
  random_ = random_ * 1664525u + 1013904223u;
  return uint8_t(14 + (random_ >> 16) % 15);
}
void Flappy::reset(uint32_t now) {
  state_ = State::Ready;
  y_ = 29;
  velocity_ = 0;
  score_ = 0;
  lastStep_ = now;
  random_ ^= now;
  pipes_[0] = {128, nextGap(), false};
  pipes_[1] = {196, nextGap(), false};
}
void Flappy::flap(uint32_t now) {
  if (state_ != State::Playing) {
    reset(now);
    state_ = State::Playing;
  }
  velocity_ = -1.65f;
}
void Flappy::tick(uint32_t now, bool paused) {
  const uint32_t elapsed = now - lastStep_;
  if (paused || state_ != State::Playing || elapsed > 200) {
    // Pause hidden play and network stalls; never jump through obstacles.
    lastStep_ = now;
    return;
  }
  uint32_t steps = elapsed / 40;
  lastStep_ += steps * 40;
  while (steps-- && state_ == State::Playing) step();
}
void Flappy::step() {
  velocity_ += .13f;
  if (velocity_ > 2.6f) velocity_ = 2.6f;
  y_ += velocity_;
  const float speed = .9f + (score_ < 20 ? score_ : 20) * .012f;
  bool hit = y_ < kTop || y_ + kBirdH >= kGround;
  for (uint8_t i = 0; i < 2; ++i) {
    Pipe& p = pipes_[i];
    p.x -= speed;
    // The cap extends two pixels beyond the pipe body on both sides.
    if (p.x - 2 < kBirdX + kBirdW && p.x + kPipeW + 2 > kBirdX &&
        (y_ < p.gapTop || y_ + kBirdH > p.gapTop + kGap)) hit = true;
    if (!p.scored && p.x + kPipeW + 2 < kBirdX) {
      p.scored = true;
      if (score_ < 999) ++score_;
    }
    if (p.x + kPipeW + 2 < 0) {
      p.x = pipes_[1 - i].x + 68;
      p.gapTop = nextGap();
      p.scored = false;
    }
  }
  if (hit) state_ = State::Over;
  if (score_ > best_) best_ = score_;
}
}  // namespace keychain
