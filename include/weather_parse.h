#pragma once
#include <stddef.h>
#include <stdint.h>

// Hardware-independent helpers for the v0.5.0 automatic Wi-Fi refresh.
namespace autosync {
constexpr uint32_t kRefreshMs = 15UL * 60UL * 1000UL;   // normal weather period
constexpr uint32_t kFirstRetryMs = 2UL * 60UL * 1000UL; // 2, 4, 8, then 15 min
constexpr uint32_t kWeatherTtlS = 1800;                  // matches web/BLE sync

struct Weather {
  int temperature10 = 0;  // tenths of a degree C
  int humidity = 0;       // %
  int code = 0;           // WMO weather code
  uint32_t observed = 0;  // UTC seconds of the Open-Meteo "current" slot
};

// Reads the "current" object of an Open-Meteo forecast reply
// (current=temperature_2m,relative_humidity_2m,weather_code&timeformat=unixtime).
// `body` need not be NUL-terminated. Rejects anything incomplete or out of range.
bool parseOpenMeteo(const char* body, size_t length, Weather& out);

// Weather refresh timing with a capped exponential back-off. millis()-wrap safe.
class Schedule {
 public:
  void dueNow(uint32_t now) { next_ = now; }
  bool due(uint32_t now) const { return int32_t(now - next_) >= 0; }
  void success(uint32_t now) {
    failures_ = 0;
    next_ = now + kRefreshMs;
  }
  void failure(uint32_t now) {
    uint32_t wait = kFirstRetryMs;
    for (uint8_t i = 0; i < failures_ && wait < kRefreshMs; ++i) wait *= 2;
    if (wait > kRefreshMs) wait = kRefreshMs;
    if (failures_ < 250) ++failures_;
    next_ = now + wait;
  }
  uint32_t nextInMs(uint32_t now) const { return due(now) ? 0 : next_ - now; }
  uint8_t failures() const { return failures_; }

 private:
  uint32_t next_ = 0;
  uint8_t failures_ = 0;
};
}  // namespace autosync
