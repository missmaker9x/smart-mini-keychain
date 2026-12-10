#include "weather_parse.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace autosync {
namespace {
// Finds `"key":` inside [begin, end) and returns the first byte of its value.
const char* valueOf(const char* begin, const char* end, const char* key) {
  const size_t n = strlen(key);
  for (const char* p = begin; p + n + 3 <= end; ++p) {
    if (p[0] != '"' || memcmp(p + 1, key, n) != 0 || p[n + 1] != '"') continue;
    const char* v = p + n + 2;
    while (v < end && (*v == ' ' || *v == '\t' || *v == '\n' || *v == '\r')) ++v;
    if (v >= end || *v != ':') continue;
    ++v;
    while (v < end && (*v == ' ' || *v == '\t' || *v == '\n' || *v == '\r')) ++v;
    return v < end ? v : nullptr;
  }
  return nullptr;
}
// Copies one JSON number token into a small buffer and parses it with strtod.
bool number(const char* v, const char* end, double& out) {
  if (!v) return false;
  char token[24];
  size_t n = 0;
  while (v + n < end && n < sizeof(token) - 1 &&
         strchr("+-.0123456789eE", v[n]))
    ++n;
  if (!n || (v + n < end && n == sizeof(token) - 1)) return false;
  memcpy(token, v, n);
  token[n] = 0;
  char* stop = nullptr;
  out = strtod(token, &stop);
  return stop == token + n && isfinite(out);
}
bool integer(const char* v, const char* end, double& out) {
  return number(v, end, out) && out == floor(out);
}
}  // namespace

bool parseOpenMeteo(const char* body, size_t length, Weather& out) {
  if (!body || !length || length > 4096) return false;
  const char* end = body + length;
  // `"current":` never matches `"current_units":`, which repeats the keys.
  const char* object = valueOf(body, end, "current");
  if (!object || *object != '{') return false;
  const char* close = static_cast<const char*>(memchr(object, '}', size_t(end - object)));
  if (!close) return false;  // "current" holds only flat numbers.
  double time, temperature, humidity, code;
  if (!integer(valueOf(object, close, "time"), close, time) ||
      !number(valueOf(object, close, "temperature_2m"), close, temperature) ||
      !integer(valueOf(object, close, "relative_humidity_2m"), close, humidity) ||
      !integer(valueOf(object, close, "weather_code"), close, code))
    return false;
  if (time < 1704067200.0 || time > 4102444800.0 || temperature < -100.0 ||
      temperature > 100.0 || humidity < 0 || humidity > 100 || code < 0 ||
      code > 99)
    return false;
  out.observed = uint32_t(time);
  out.temperature10 = int(lround(temperature * 10.0));
  out.humidity = int(humidity);
  out.code = int(code);
  return true;
}
}  // namespace autosync
