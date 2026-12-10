#include <string.h>

#include "companion.h"
namespace companion {
static uint16_t u16(const uint8_t* p) {
  return uint16_t(p[0]) | uint16_t(p[1]) << 8;
}
static uint32_t u32(const uint8_t* p) {
  return uint32_t(u16(p)) | uint32_t(u16(p + 2)) << 16;
}
uint8_t Decoder::time(Data& d, uint64_t utc, int offset, uint64_t now) {
  if (utc < 1704067200ULL || utc > 4102444800ULL || offset < -840 ||
      offset > 840)
    return 1;
  d.epoch = utc;
  d.offset = int16_t(offset);
  d.anchorMs = now;
  d.timeValid = true;
  return 0;
}
uint8_t Decoder::weather(Data& d, int t, int hum, int code, uint32_t observed,
                         uint32_t expires, const char* city, uint64_t now) {
  if (!d.timeValid || t < -1000 || t > 1000 || hum < 0 || hum > 100 ||
      code < 0 || code > 99 || observed < 1704067200UL ||
      uint64_t(observed) > d.utc(now) + 300 || expires < observed ||
      expires - observed > 3600)
    return 1;
  size_t n = 0;
  while (n < 49 && city[n]) {
    if (city[n] < 32 || city[n] > 126) return 1;
    ++n;
  }
  if (n == 0 || n > 48) return 1;
  d.temperature = int16_t(t);
  d.humidity = uint8_t(hum);
  d.condition = uint8_t(code);
  d.observed = observed;
  d.expires = expires;
  memcpy(d.city, city, n + 1);
  d.weatherValid = true;
  return 0;
}
Decoder::Reply Decoder::receive(Data& d, const uint8_t* f, size_t n,
                                uint64_t now) {
  Reply r;
  r.complete = true;
  if (n >= 4) {
    r.type = f[1];
    r.request = u16(f + 2);
  }
  if (n < 7 || n > 20 || f[0] != 1 || f[6] != n - 7 || !f[5] || f[5] > 20 ||
      f[4] >= f[5] || (f[4] + 1 < f[5] && f[6] != 13)) {
    next_ = 0;
    return r;
  }
  if (f[4] == 0) {
    next_ = 0;
    length_ = 0;
    request_ = r.request;
    type_ = r.type;
    total_ = f[5];
    started_ = now;
  }
  if (now - started_ > 3000 || next_ != f[4] || request_ != r.request ||
      type_ != r.type || total_ != f[5] || length_ + f[6] > 256) {
    next_ = 0;
    return r;
  }
  memcpy(bytes_ + length_, f + 7, f[6]);
  length_ += f[6];
  next_++;
  if (next_ < total_) {
    r.complete = false;
    return r;
  }
  next_ = 0;
  uint32_t hash = 2166136261u;
  for (size_t i = 0; i < length_; i++) hash = (hash ^ bytes_[i]) * 16777619u;
  if (cached_ && r.request == cachedRequest_) {
    r.code = type_ == cachedType_ && hash == cachedHash_ ? cachedCode_ : 1;
    return r;
  }
  if (type_ == 1 && length_ == 10)
    r.code = time(d, uint64_t(u32(bytes_)) | (uint64_t(u32(bytes_ + 4)) << 32),
                  int16_t(u16(bytes_ + 8)), now);
  else if (type_ == 2 && length_ >= 13 && length_ <= 60) {
    char city[49] = {0};
    memcpy(city, bytes_ + 12, length_ - 12);
    bool noNull = true;
    for (size_t i = 12; i < length_; i++)
      if (!bytes_[i]) noNull = false;
    if (noNull)
      r.code = weather(d, int16_t(u16(bytes_)), bytes_[2], bytes_[3],
                       u32(bytes_ + 4), u32(bytes_ + 8), city, now);
  } else if (type_ == 6 && length_ == 0)
    r.code = 0;
  cached_ = true;
  cachedRequest_ = r.request;
  cachedType_ = type_;
  cachedHash_ = hash;
  cachedCode_ = r.code;
  return r;
}
}  // namespace companion
