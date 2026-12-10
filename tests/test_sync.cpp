#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "companion.h"
using companion::Data;
using companion::Decoder;
static void put32(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; i++) p[i] = uint8_t(v >> (8 * i));
}
static uint16_t request = 1;
static Decoder::Reply send(Decoder& decoder, Data& d, uint8_t type,
                           const uint8_t* p, size_t n, uint64_t now) {
  uint16_t id = request++;
  size_t total = n ? (n + 12) / 13 : 1;
  Decoder::Reply r;
  for (size_t seq = 0; seq < total; seq++) {
    size_t size = n - seq * 13;
    if (size > 13) size = 13;
    uint8_t frame[20] = {1,
                         type,
                         uint8_t(id),
                         uint8_t(id >> 8),
                         uint8_t(seq),
                         uint8_t(total),
                         uint8_t(size)};
    if (size) memcpy(frame + 7, p + seq * 13, size);
    r = decoder.receive(d, frame, size + 7, now);
    assert(r.complete == (seq + 1 == total));
  }
  return r;
}
int main() {
  Data d;
  Decoder decoder;
  assert(!d.timeValid && d.stale(0));
  assert(Decoder::time(d, 1800000000, 420, 1000) == 0);
  assert(d.utc(5100) == 1800000004);
  assert(Decoder::time(d, 0, 420, 1000) == 1 && d.timeValid);
  assert(Decoder::weather(d, 290, 70, 0, 1800000000, 1800001800, "Ho Chi Minh",
                          1500) == 0);
  assert(!d.stale(2000) && d.stale(1801000));
  assert(Decoder::weather(d, 400, 101, 0, 1800000000, 1800001800, "Different",
                          1500) == 1 &&
         !strcmp(d.city, "Ho Chi Minh"));
  assert(Decoder::weather(d, 400, 70, 0, 1800000400, 1800001800, "Future",
                          1500) == 1);
  assert(Decoder::weather(d, 400, 70, 0, 1800000000, 1800008000, "Long TTL",
                          1500) == 1);
  uint8_t time[10] = {0};
  put32(time, 1800000000);
  time[8] = 0xa4;
  time[9] = 1;
  assert(send(decoder, d, 1, time, 10, 1000).code == 0);
  uint8_t w[23] = {0x22, 1, 70, 0};
  put32(w + 4, 1800000000);
  put32(w + 8, 1800001800);
  memcpy(w + 12, "Ho Chi Minh", 11);
  assert(send(decoder, d, 2, w, sizeof(w), 1500).code == 0 &&
         d.temperature == 290);
  uint8_t duplicate[17] = {1, 1, 99, 0, 0, 1, 10};
  memcpy(duplicate + 7, time, 10);
  assert(decoder.receive(d, duplicate, 17, 2000).code == 0);
  assert(decoder.receive(d, duplicate, 17, 4000).code == 0 &&
         d.anchorMs == 2000);
  duplicate[7]++;
  assert(decoder.receive(d, duplicate, 17, 4001).code == 1);
  uint8_t first[20] = {1, 2, 100, 0, 0, 2, 13};
  memcpy(first + 7, w, 13);
  assert(!decoder.receive(d, first, 20, 5000).complete);
  uint8_t second[17] = {1, 2, 100, 0, 1, 2, 10};
  memcpy(second + 7, w + 13, 10);
  assert(decoder.receive(d, second, 17, 8001).code == 1);
  uint32_t r = 12345;
  for (int i = 0; i < 20000; i++) {
    uint8_t fuzz[32];
    for (auto& b : fuzz) {
      r = r * 1664525 + 1013904223;
      b = uint8_t(r >> 24);
    }
    decoder.receive(d, fuzz, r % 33, 9000 + i);
  }
  puts(
      "PASS: UTC/timezone, weather TTL/validation, atomic commit, "
      "fragmentation, request dedup, assembly timeout, 20k malformed frames");
}
