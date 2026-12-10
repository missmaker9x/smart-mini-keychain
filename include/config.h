#pragma once
#include <stdint.h>

namespace config {
constexpr uint8_t kSda = 4;
constexpr uint8_t kScl = 5;
constexpr uint8_t kButton = 3;        // Normally open button to GND.
constexpr uint8_t kPhotoButton = 7;   // New dedicated photo button to GND.
constexpr uint8_t kTouch = 6;         // TTP223, 3.3 V, direct / active-high.
constexpr uint8_t kOledAddress = 0;   // 0 = detect 0x3C, then 0x3D.
constexpr uint8_t kOledRotation = 0;  // 0 or 2 for landscape.
constexpr uint32_t kI2cHz = 400000;
constexpr uint32_t kFrameMs = 40;
constexpr uint32_t kDebounceMs = 40;
constexpr uint32_t kTouchStartupMs = 1000;
constexpr uint32_t kHoldMs = 1000;
constexpr uint32_t kGameStartHoldMs = 2000;
constexpr uint32_t kGameExitHoldMs = 2000;
constexpr uint32_t kHomeHoldMs = 3000;
// v0.4.7: every page stays fully bright, then switches off after 30 s untouched.
constexpr uint32_t kDisplayOffMs = 30000;
constexpr uint32_t kPairWindowMs = 300000;
// Audio deliberately absent. GPIO10 remains an undriven input.
}  // namespace config
