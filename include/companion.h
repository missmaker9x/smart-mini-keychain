#pragma once
#include <stddef.h>
#include <stdint.h>

namespace companion {
constexpr const char* kVersion = "0.5.0";
constexpr const char* kName = "Mini Key C3";
struct Data {
  bool timeValid = false, weatherValid = false;
  uint64_t epoch = 0, anchorMs = 0;
  int16_t offset = 0, temperature = 0;
  uint8_t humidity = 0, condition = 0;
  uint32_t observed = 0, expires = 0;
  char city[49] = {0};
  uint64_t utc(uint64_t ms) const {
    return timeValid ? epoch + (ms - anchorMs) / 1000 : 0;
  }
  bool stale(uint64_t ms) const {
    return !timeValid || !weatherValid || utc(ms) >= expires;
  }
};
class Decoder {
 public:
  // Same seven-byte binary envelope as the published Pocket v1 contract.
  struct Reply {
    bool complete = false;
    uint16_t request = 0;
    uint8_t type = 0, code = 1;
  };
  Reply receive(Data& data, const uint8_t* frame, size_t length, uint64_t now);
  static uint8_t time(Data& data, uint64_t utc, int offset, uint64_t now);
  static uint8_t weather(Data& data, int temperature, int humidity, int code,
                         uint32_t observed, uint32_t expires, const char* city,
                         uint64_t now);
  void reset() {
    next_ = 0;
    length_ = 0;
    cached_ = false;
  }

 private:
  uint8_t bytes_[256] = {0}, next_ = 0, total_ = 0, type_ = 0, cachedType_ = 0,
          cachedCode_ = 0;
  uint16_t request_ = 0, cachedRequest_ = 0;
  size_t length_ = 0;
  uint64_t started_ = 0;
  uint32_t cachedHash_ = 0;
  bool cached_ = false;
};
}  // namespace companion
void companionBegin();
void companionPoll(uint32_t now);
const companion::Data& companionData();
bool companionConnected();
bool companionHidReady();
void companionPhoto(uint32_t now);
void companionPair(uint32_t now);
bool companionCodeRequested(uint32_t now);
void companionCodeUsed();
// v0.5.0 automatic Wi-Fi refresh (loop context only; never jumps pages).
uint8_t companionAutoTime(uint64_t utc, int offset);
uint8_t companionAutoWeather(int temp, int humidity, int condition,
                             uint32_t observed, uint32_t expires, const char* city);
uint64_t companionUtcNow();
void companionForgetPrompt(uint32_t now);
bool companionConfirmForget(uint32_t now);
void companionSuspend(bool value);
const char* companionNotice(uint32_t now);
bool companionPinVisible(uint32_t now);
// UI events raised by BLE callbacks, consumed once by the main loop.
enum CompanionEvent : uint8_t {
  kEventNone = 0, kEventPasskey = 1, kEventPaired = 2, kEventRejected = 4
};
uint8_t companionTakeEvents();
uint32_t companionLastPhotoMs();
bool companionOwnerSet();
uint32_t companionPairSecondsLeft(uint32_t now);
void companionDiagnostics(char* out, size_t size);
uint8_t companionTakeSyncPage();
uint32_t companionPin();
const char* companionPhotoStatus();
