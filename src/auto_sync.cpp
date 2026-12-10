#include "auto_sync.h"

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_sntp.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <sys/time.h>
#include <time.h>

#include <atomic>

#include "companion.h"
#include "keychain_private.h"
#include "root_ca.h"
#include "weather_parse.h"

namespace {
constexpr uint32_t kNtpIntervalMs = 6UL * 3600UL * 1000UL;
constexpr uint64_t kMinUtc = 1704067200ULL;  // 2024-01-01

// Defaults come from device_secrets.json "location" (tools/keychain.py set-city).
struct Settings {
  Settings() { snprintf(city, sizeof(city), "%s", provisioning::kCity); }
  char city[49];
  float lat = provisioning::kLatitude, lon = provisioning::kLongitude;
  int16_t offset = provisioning::kUtcOffsetMinutes;
};

Preferences prefs;
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
Settings settings;          // guarded by `lock`
autosync::Weather mailbox;  // guarded by `lock`
char mailboxCity[49] = "";
bool mailboxReady = false;
char lastError[24] = "";    // guarded by `lock`
uint32_t nextFetchInMs = 0; // guarded by `lock`

std::atomic<bool> ntpFresh(false), ntpOk(false), forceFetch(false),
    started(false), clockValid(false);
std::atomic<uint32_t> ntpAt(0), weatherAt(0);
TaskHandle_t task = nullptr;

void setError(const char* text) {
  portENTER_CRITICAL(&lock);
  snprintf(lastError, sizeof(lastError), "%s", text);
  portEXIT_CRITICAL(&lock);
}
Settings copySettings() {
  portENTER_CRITICAL(&lock);
  Settings s = settings;
  portEXIT_CRITICAL(&lock);
  return s;
}
void onNtp(struct timeval*) { ntpFresh = true; }

// One HTTPS GET (HTTP/1.0, so no chunked encoding). Background task only.
bool fetchWeather(const Settings& s, autosync::Weather& out) {
  static const char kHost[] = "api.open-meteo.com";
  char request[320];
  snprintf(request, sizeof(request),
           "GET /v1/forecast?latitude=%.4f&longitude=%.4f"
           "&current=temperature_2m,relative_humidity_2m,weather_code"
           "&timeformat=unixtime&timezone=UTC HTTP/1.0\r\n"
           "Host: %s\r\nUser-Agent: mini-key-c3\r\nConnection: close\r\n\r\n",
           double(s.lat), double(s.lon), kHost);
  WiFiClientSecure client;
  client.setCACert(kOpenMeteoRootCa);  // real certificate check, never insecure
  client.setHandshakeTimeout(12);
  client.setTimeout(8);  // seconds, for reads
  if (!client.connect(kHost, 443, 8000)) {
    char text[24];
    snprintf(text, sizeof(text), "tls %d", client.lastError(nullptr, 0));
    setError(text);
    return false;
  }
  client.print(request);
  static char body[4097];  // worker task only
  size_t length = 0;
  const uint32_t t0 = millis();
  while ((client.connected() || client.available()) && length < sizeof(body) - 1 &&
         millis() - t0 < 10000) {
    const int n = client.read(reinterpret_cast<uint8_t*>(body + length),
                              sizeof(body) - 1 - length);
    if (n > 0) length += size_t(n);
    else delay(10);
  }
  client.stop();
  body[length] = 0;
  int status = 0;
  if (length < 12 || sscanf(body, "HTTP/%*d.%*d %d", &status) != 1) {
    setError(length ? "bad http" : "no reply");
    return false;
  }
  if (status != 200) {
    char text[24];
    snprintf(text, sizeof(text), "http %d", status);
    setError(text);
    return false;
  }
  const char* json = strstr(body, "\r\n\r\n");
  if (!json || length == sizeof(body) - 1) {
    setError(json ? "reply too big" : "bad http");
    return false;
  }
  json += 4;
  if (!autosync::parseOpenMeteo(json, size_t(body + length - json), out)) {
    setError("bad reply");
    return false;
  }
  return true;
}

void worker(void*) {
  autosync::Schedule schedule;
  schedule.dueNow(millis());
  for (;;) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
    const uint32_t now = millis();
    if (forceFetch.exchange(false)) schedule.dueNow(now);
    portENTER_CRITICAL(&lock);
    nextFetchInMs = schedule.nextInMs(now);
    portEXIT_CRITICAL(&lock);
    // TLS needs a correct clock to check certificate dates.
    if (!clockValid || WiFi.status() != WL_CONNECTED || !schedule.due(now))
      continue;
    const Settings s = copySettings();
    autosync::Weather w;
    const uint32_t t0 = millis();
    if (fetchWeather(s, w)) {
      portENTER_CRITICAL(&lock);
      mailbox = w;
      memcpy(mailboxCity, s.city, sizeof(mailboxCity));
      mailboxReady = true;
      lastError[0] = 0;
      portEXIT_CRITICAL(&lock);
      schedule.success(millis());
      Serial.printf("AUTO: weather %s %d.%d C, %u ms, heap %u\n", s.city,
                    w.temperature10 / 10, abs(w.temperature10 % 10),
                    unsigned(millis() - t0), unsigned(ESP.getFreeHeap()));
    } else {
      schedule.failure(millis());
      Serial.printf("AUTO: weather failed (%s), retry in %lu s\n", lastError,
                    (unsigned long)(schedule.nextInMs(millis()) / 1000));
    }
  }
}

void loadSettings() {
  prefs.begin("keychain_auto", false);
  // A firmware built with a different default city replaces the one saved
  // from the web page; re-uploading with the same city keeps the web choice.
  if (prefs.getUInt("default_id", 0) != provisioning::kLocationId) {
    for (const char* key : {"city", "lat", "lon", "offset"})
      if (prefs.isKey(key)) prefs.remove(key);
    prefs.putUInt("default_id", provisioning::kLocationId);
    Serial.println("AUTO: new default city from this firmware");
  }
  Settings s;
  const String city = prefs.getString("city", s.city);
  if (city.length() && city.length() < sizeof(s.city))
    snprintf(s.city, sizeof(s.city), "%s", city.c_str());
  s.lat = prefs.getFloat("lat", s.lat);
  s.lon = prefs.getFloat("lon", s.lon);
  const int offset = prefs.getShort("offset", s.offset);
  if (offset >= -840 && offset <= 840) s.offset = int16_t(offset);
  portENTER_CRITICAL(&lock);
  settings = s;
  portEXIT_CRITICAL(&lock);
}

// Re-commit the current clock with the saved timezone (loop context only).
void applyOffset(int offset) {
  const uint64_t utc = companionUtcNow();
  if (utc >= kMinUtc) companionAutoTime(utc, offset);
}
}  // namespace

void autoSyncBegin() {
  loadSettings();
  sntp_set_time_sync_notification_cb(onNtp);
  sntp_set_sync_interval(kNtpIntervalMs);
  configTime(0, 0, "pool.ntp.org", "time.google.com", "time.cloudflare.com");
  Serial.printf("AUTO: NTP + Open-Meteo every %lu min, city %s, UTC%+d min\n",
                (unsigned long)(autosync::kRefreshMs / 60000),
                copySettings().city, int(copySettings().offset));
}

void autoSyncPoll(uint32_t now) {
  (void)now;
  if (!started && WiFi.status() == WL_CONNECTED) {
    // Low priority, same as the Arduino loop: games and BLE keep running.
    if (xTaskCreate(worker, "auto_sync", 10240, nullptr, 1, &task) == pdPASS)
      started = true;
  }
  if (ntpFresh.exchange(false)) {
    const time_t utc = time(nullptr);
    if (uint64_t(utc) >= kMinUtc &&
        companionAutoTime(uint64_t(utc), copySettings().offset) == 0) {
      const bool first = !ntpOk;
      ntpOk = true;
      ntpAt = millis();
      if (first) Serial.printf("AUTO: NTP time %lu\n", (unsigned long)utc);
    }
  }
  // mbedTLS checks certificate dates against the system clock. If NTP has
  // not answered but a manual web/BLE sync set our clock, lend it that time.
  if (!ntpOk && uint64_t(time(nullptr)) < kMinUtc) {
    const uint64_t utc = companionUtcNow();
    if (utc >= kMinUtc) {
      struct timeval tv = {time_t(utc), 0};
      settimeofday(&tv, nullptr);
    }
  }
  clockValid = uint64_t(time(nullptr)) >= kMinUtc;
  autosync::Weather w;
  char city[49];
  bool ready = false;
  portENTER_CRITICAL(&lock);
  if (mailboxReady) {
    w = mailbox;
    memcpy(city, mailboxCity, sizeof(city));
    mailboxReady = false;
    ready = true;
  }
  portEXIT_CRITICAL(&lock);
  if (!ready) return;
  const uint64_t utc = companionUtcNow();
  // Fresh for 30 min from now, but never more than 1 h after the data slot.
  uint64_t expires = utc + autosync::kWeatherTtlS;
  if (expires > uint64_t(w.observed) + 3600) expires = uint64_t(w.observed) + 3600;
  if (companionAutoWeather(w.temperature10, w.humidity, w.code, w.observed,
                           uint32_t(expires), city) == 0)
    weatherAt = uint32_t(utc);
  else
    setError("rejected");
}

bool autoSyncNtpOk() { return ntpOk; }
uint32_t autoSyncWeatherAt() { return weatherAt; }

const char* autoSyncOledState() {
  if (WiFi.status() != WL_CONNECTED) return "WAITING FOR WIFI";
  if (!clockValid) return "GETTING TIME...";
  portENTER_CRITICAL(&lock);
  const bool failed = lastError[0] != 0;
  portEXIT_CRITICAL(&lock);
  if (failed) return "NET ERROR, RETRYING";
  return weatherAt ? "AUTO UPDATED" : "GETTING WEATHER...";
}

bool autoSyncSaveSettings(const char* city, double lat, double lon, int offset) {
  size_t n = 0;
  while (city && city[n] && n < 49) {
    if (city[n] < 32 || city[n] > 126 || city[n] == '"' || city[n] == '\\')
      return false;
    ++n;
  }
  if (!city || n == 0 || n > 48 || !(lat >= -90 && lat <= 90) ||
      !(lon >= -180 && lon <= 180) || offset < -840 || offset > 840)
    return false;
  Settings s;
  memcpy(s.city, city, n + 1);
  s.lat = float(lat);
  s.lon = float(lon);
  s.offset = int16_t(offset);
  portENTER_CRITICAL(&lock);
  settings = s;
  portEXIT_CRITICAL(&lock);
  prefs.putString("city", s.city);
  prefs.putFloat("lat", s.lat);
  prefs.putFloat("lon", s.lon);
  prefs.putShort("offset", s.offset);
  applyOffset(offset);
  forceFetch = true;
  if (task) xTaskNotifyGive(task);
  Serial.printf("AUTO: settings saved: %s (%.4f, %.4f) UTC%+d min\n", s.city,
                lat, lon, offset);
  return true;
}

void autoSyncRemember(int offset) {
  if (offset < -840 || offset > 840) return;
  portENTER_CRITICAL(&lock);
  const bool changed = settings.offset != offset;
  settings.offset = int16_t(offset);
  portEXIT_CRITICAL(&lock);
  if (changed) prefs.putShort("offset", int16_t(offset));
}

void autoSyncStatus(char* out, size_t size, bool full) {
  const Settings s = copySettings();
  char error[24];
  portENTER_CRITICAL(&lock);
  memcpy(error, lastError, sizeof(error));
  const uint32_t next = nextFetchInMs;
  portEXIT_CRITICAL(&lock);
  const uint64_t utc = companionUtcNow();
  const uint32_t at = weatherAt;
  const long weatherAge = at && utc >= at ? long(utc - at) : -1;
  const long ntpAge = ntpOk ? long((millis() - ntpAt) / 1000) : -1;
  int n = snprintf(out, size,
                   "{\"ntp_ok\":%s,\"ntp_age_s\":%ld,\"weather_age_s\":%ld,"
                   "\"next_in_s\":%lu,\"last_error\":\"%s\",\"offset\":%d",
                   ntpOk ? "true" : "false", ntpAge, weatherAge,
                   (unsigned long)(next / 1000), error, int(s.offset));
  if (n < 0 || size_t(n) >= size) {
    if (size) snprintf(out, size, "{}");
    return;
  }
  // City names are validated printable ASCII without quotes/backslashes.
  if (full)
    snprintf(out + n, size - size_t(n),
             ",\"city\":\"%s\",\"lat\":%.4f,\"lon\":%.4f}", s.city,
             double(s.lat), double(s.lon));
  else
    snprintf(out + n, size - size_t(n), "}");
}
