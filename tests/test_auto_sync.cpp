#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "weather_parse.h"
using autosync::Schedule;
using autosync::Weather;
using autosync::parseOpenMeteo;

static bool parse(const char* s, Weather& w) { return parseOpenMeteo(s, strlen(s), w); }

// Real reply captured from api.open-meteo.com (2026-12-08).
static const char* kReal =
    "{\"latitude\":10.790861,\"longitude\":106.6313,\"generationtime_ms\":0.149,"
    "\"utc_offset_seconds\":0,\"timezone\":\"GMT\",\"timezone_abbreviation\":\"GMT\","
    "\"elevation\":7.0,\"current_units\":{\"time\":\"unixtime\",\"interval\":\"seconds\","
    "\"temperature_2m\":\"\xC2\xB0" "C\",\"relative_humidity_2m\":\"%\",\"weather_code\":\"wmo code\"},"
    "\"current\":{\"time\":1796675400,\"interval\":900,\"temperature_2m\":26.6,"
    "\"relative_humidity_2m\":93,\"weather_code\":3}}";

static void testParser() {
  Weather w;
  assert(parse(kReal, w));
  assert(w.observed == 1796675400u && w.temperature10 == 266 && w.humidity == 93 && w.code == 3);
  // Negative, rounding, whitespace, key order.
  assert(parse("{ \"current\" : { \"weather_code\" : 71 , \"temperature_2m\" : -3.45 ,"
               " \"relative_humidity_2m\" : 0, \"time\" : 1735689600 } }", w));
  assert(w.temperature10 == -35 && w.code == 71 && w.humidity == 0);
  assert(parse("{\"current\":{\"time\":1735689600,\"temperature_2m\":30,"
               "\"relative_humidity_2m\":100,\"weather_code\":0}}", w));
  assert(w.temperature10 == 300);
  // Only current_units (no numbers) must not parse.
  assert(!parse("{\"current_units\":{\"time\":\"unixtime\",\"temperature_2m\":\"C\","
                "\"relative_humidity_2m\":\"%\",\"weather_code\":\"wmo\"}}", w));
  // Missing / wrong / out-of-range fields.
  const char* bad[] = {
      "", "{}", "{\"current\":null}", "{\"current\":{\"time\":1735689600}}",
      "{\"current\":{\"time\":1735689600,\"temperature_2m\":20,\"relative_humidity_2m\":50}}",
      "{\"current\":{\"time\":\"x\",\"temperature_2m\":20,\"relative_humidity_2m\":50,\"weather_code\":1}}",
      "{\"current\":{\"time\":1735689600,\"temperature_2m\":200,\"relative_humidity_2m\":50,\"weather_code\":1}}",
      "{\"current\":{\"time\":1735689600,\"temperature_2m\":20,\"relative_humidity_2m\":101,\"weather_code\":1}}",
      "{\"current\":{\"time\":1735689600,\"temperature_2m\":20,\"relative_humidity_2m\":50,\"weather_code\":100}}",
      "{\"current\":{\"time\":1735689600,\"temperature_2m\":20,\"relative_humidity_2m\":50.5,\"weather_code\":1}}",
      "{\"current\":{\"time\":100,\"temperature_2m\":20,\"relative_humidity_2m\":50,\"weather_code\":1}}",
      "{\"current\":{\"time\":1735689600,\"temperature_2m\":nan,\"relative_humidity_2m\":50,\"weather_code\":1}}",
      "{\"current\":{\"time\":1735689600,\"temperature_2m\":20,\"relative_humidity_2m\":50,\"weather_code\":1",
      "{\"error\":true,\"reason\":\"Parameter 'current' is invalid\"}"};
  for (const char* s : bad) assert(!parse(s, w));
  // Truncation at every length must never crash or read past the buffer.
  char copy[512];
  const size_t n = strlen(kReal);
  for (size_t cut = 0; cut < n; ++cut) {
    memcpy(copy, kReal, cut);  // no NUL: the parser must honour the length
    assert(!parseOpenMeteo(copy, cut, w) || cut > n - 3);
  }
  // Pseudo-random garbage.
  uint32_t seed = 1;
  for (int i = 0; i < 20000; ++i) {
    const size_t len = 1 + i % 300;
    for (size_t k = 0; k < len; ++k) {
      seed = seed * 1103515245u + 12345u;
      copy[k] = "{}\":,.-0123456789current_timeweather"[(seed >> 16) % 36];
    }
    parseOpenMeteo(copy, len, w);
  }
}

static void testSchedule() {
  Schedule s;
  s.dueNow(1000);
  assert(s.due(1000) && s.nextInMs(1000) == 0);
  s.success(1000);
  assert(!s.due(1000 + autosync::kRefreshMs - 1) && s.due(1000 + autosync::kRefreshMs));
  // Back-off 2, 4, 8, 15, 15 minutes.
  const uint32_t m = 60000;
  const uint32_t expect[] = {2 * m, 4 * m, 8 * m, 15 * m, 15 * m, 15 * m};
  uint32_t now = 5000;
  for (uint32_t wait : expect) {
    s.failure(now);
    assert(!s.due(now + wait - 1) && s.due(now + wait));
    now += wait;
  }
  s.success(now);
  s.failure(now);
  assert(s.nextInMs(now) == 2 * m);
  // millis() wraparound.
  now = 0xFFFFFFFFu - 1000;
  s.success(now);
  assert(!s.due(now + 5000) && s.due(now + autosync::kRefreshMs));
  assert(s.nextInMs(now + 5000) == autosync::kRefreshMs - 5000);
}

int main() {
  testParser();
  testSchedule();
  puts("PASS: Open-Meteo parser (real reply, ranges, truncation, 20k garbage), refresh back-off, millis wraparound");
  return 0;
}
