#pragma once
#include <stdint.h>

struct InputEvent {
  bool pressed = false;
  bool released = false;
  uint32_t heldMs = 0;
};

// Hardware-independent active/inactive debouncer. Require an inactive level
// after startup before accepting presses, including a finger present at boot.
class DebouncedInput {
 public:
  explicit DebouncedInput(uint32_t debounceMs) : debounceMs_(debounceMs) {}
  InputEvent update(bool active, uint32_t now) {
    InputEvent event;
    if (!initialized_) {
      initialized_ = true;
      raw_ = stable_ = active;
      rawSince_ = now;
    }
    if (active != raw_) {
      raw_ = active;
      rawSince_ = now;
    }
    if (uint32_t(now - rawSince_) < debounceMs_) return event;
    if (!armed_) {
      stable_ = raw_;
      if (!raw_) armed_ = true;
      return event;
    }
    if (stable_ == raw_) return event;
    stable_ = raw_;
    if (stable_) {
      pressedAt_ = now;
      event.pressed = true;
    } else {
      event.released = true;
      event.heldMs = uint32_t(now - pressedAt_);
    }
    return event;
  }
 private:
  uint32_t debounceMs_, rawSince_ = 0, pressedAt_ = 0;
  bool initialized_ = false, raw_ = false, stable_ = false, armed_ = false;
};
