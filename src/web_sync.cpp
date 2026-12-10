#include "web_sync.h"

#include <Update.h>
#include <WebServer.h>
#include <mbedtls/md.h>
#include <WiFi.h>
#include <esp_timer.h>
#include <math.h>
#include <stdlib.h>

#include "auto_sync.h"
#include "companion.h"
#include "keychain_private.h"
#include "web_page.h"

extern uint8_t companionSetTime(uint64_t utc, int offset);
extern uint8_t companionSetWeather(int temp, int humidity, int condition,
                                   uint32_t observed, uint32_t expires,
                                   const char* city);
namespace {
WebServer web(80);
bool started = false;
uint8_t failures = 0;
uint32_t blockedUntil = 0;
String quote(const char* p) {
  String s = "\"";
  for (; *p; p++) {
    if (*p == '"' || *p == '\\') s += '\\';
    s += *p;
  }
  return s + "\"";
}
void json(int code, const String& body) {
  web.sendHeader("Cache-Control", "no-store");
  web.sendHeader("X-Content-Type-Options", "nosniff");
  web.send(code, "application/json; charset=utf-8", body);
}
bool sameOrigin() {
  String host = web.hostHeader();
  String ip = WiFi.localIP().toString();
  String local = String(provisioning::kOtaHostname) + ".local";
  if (host != ip && host != ip + ":80" && host != local &&
      host != local + ":80")
    return false;
  return !web.hasHeader("Origin") ||
         web.header("Origin") == String("http://") + host;
}
bool pinMatches() {
  if (!companionPinVisible(millis())) return false;
  String value = web.header("X-Keychain-Pin");
  char code[7];
  snprintf(code, sizeof(code), "%06lu", (unsigned long)companionPin());
  return value.length() == 6 && value == code;
}
bool authorize() {
  uint32_t now = millis();
  if (!sameOrigin()) {
    json(403, "{\"error\":\"Invalid request origin.\"}");
    return false;
  }
  if (int32_t(blockedUntil - now) > 0) {
    json(429, "{\"error\":\"Too many wrong codes. Wait 30 seconds and try again.\"}");
    return false;
  }
  if (!pinMatches()) {
    if (++failures >= 5) {
      blockedUntil = now + 30000;
      failures = 0;
    }
    json(401,
         "{\"error\":\"Wrong or expired code. Hold GPIO7 for 3 seconds, then release "
         "to show a new code.\"}");
    return false;
  }
  failures = 0;
  companionCodeUsed();  // Web sync accepted the code: hide it on the OLED.
  return true;
}
// ---- v0.4.8 backup firmware update over HTTP (POST /api/update) ----
// Needs BOTH the 6-digit code shown on the OLED (physical presence) and
//   X-Update-Key = hex(sha256(md5(ota_password) + ":" + code))
// which only the build machine (device_secrets.json) can compute. A sniffed
// key is useless once the code changes. Independent of ArduinoOTA/UDP.
bool updateOk = false;
int updateCode = 0;  // 0 = no attempt, 401/403/429 auth, 500 flash error
String updateError;
uint32_t restartAt = 0;
String updateKeyFor(const char* code) {
  String input = String(provisioning::kOtaPasswordHash) + ":" + code;
  uint8_t digest[32];
  mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),
             reinterpret_cast<const uint8_t*>(input.c_str()), input.length(),
             digest);
  char hex[65];
  for (int i = 0; i < 32; ++i) snprintf(hex + i * 2, 3, "%02x", digest[i]);
  return String(hex);
}
int updateAuthorize() {
  const uint32_t now = millis();
  if (!sameOrigin()) return 403;
  if (int32_t(blockedUntil - now) > 0) return 429;
  char code[7];
  snprintf(code, sizeof(code), "%06lu", (unsigned long)companionPin());
  if (!pinMatches() || web.header("X-Update-Key") != updateKeyFor(code)) {
    if (++failures >= 5) {
      blockedUntil = now + 30000;
      failures = 0;
    }
    return 401;
  }
  failures = 0;
  return 0;
}
void updateUpload() {
  HTTPUpload& up = web.upload();
  if (up.status == UPLOAD_FILE_START) {
    updateOk = false;
    updateError = "";
    updateCode = updateAuthorize();
    if (updateCode) return;
    companionSuspend(true);
    Serial.println("HTTP-OTA: receiving firmware; keep power connected");
    if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) {
      updateCode = 500;
      updateError = Update.errorString();
      return;
    }
    const String md5 = web.header("X-Firmware-MD5");
    if (md5.length() == 32) Update.setMD5(md5.c_str());
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (updateCode) return;
    if (Update.write(up.buf, up.currentSize) != up.currentSize) {
      updateCode = 500;
      updateError = Update.errorString();
      Update.abort();
    }
  } else if (up.status == UPLOAD_FILE_END) {
    if (updateCode) return;
    if (Update.end(true)) {
      updateOk = true;
    } else {
      updateCode = 500;
      updateError = Update.errorString();
    }
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    if (!updateCode) {
      Update.abort();
      updateCode = 500;
      updateError = "upload aborted";
    }
  }
}
void updateFinish() {
  if (updateOk && !updateCode) {
    json(200, "{\"ok\":true,\"type\":\"firmware\",\"rebooting\":true}");
    Serial.println("HTTP-OTA: verified; rebooting");
    restartAt = millis() + 800;
    return;
  }
  if (updateCode == 500 || !updateCode) companionSuspend(false);
  if (updateCode == 403)
    json(403, "{\"error\":\"origin\"}");
  else if (updateCode == 429)
    json(429, "{\"error\":\"locked; wait 30 s\"}");
  else if (updateCode == 401)
    json(401, "{\"error\":\"code or update key wrong/expired\"}");
  else
    json(500, String("{\"error\":") +
                  quote(updateError.length() ? updateError.c_str()
                                             : "no firmware received") +
                  "}");
  updateCode = 0;
}
bool number(const char* name, int64_t& result) {
  if (!web.hasArg(name)) return false;
  String s = web.arg(name);
  if (!s.length() || s.length() > 20) return false;
  char* end = nullptr;
  errno = 0;
  result = strtoll(s.c_str(), &end, 10);
  return !errno && end != s.c_str() && *end == 0;
}
void status() {
  if (web.hasHeader("X-Keychain-Pin") && !authorize()) return;
  const auto& d = companionData();
  uint64_t now = uint64_t(esp_timer_get_time() / 1000);
  bool full = pinMatches() && sameOrigin();
  String body =
      String("{\"version\":\"") + companion::kVersion +
      "\",\"chip\":\"esp32c3\",\"game\":\"flappy-key\",\"games\":[\"flappy-key\",\"snake\"],\"snake_left_gpio\":3,\"snake_right_gpio\":7,\"ble_connected\":" +
      (companionConnected() ? "true" : "false") +
      ",\"hid_ready\":" + (companionHidReady() ? "true" : "false") +
      ",\"owner_set\":" + (companionOwnerSet() ? "true" : "false") +
      ",\"pair_window_s\":" + String(companionPairSecondsLeft(millis())) +
      ",\"heap\":" + ESP.getFreeHeap() +
      ",\"time_valid\":" + (d.timeValid ? "true" : "false") +
      ",\"weather_valid\":" + (full && d.weatherValid ? "true" : "false");
  if (full && d.timeValid) {
    uint64_t seconds = d.utc(now);
    int64_t local = int64_t(seconds) + int64_t(d.offset) * 60;
    char clock[16], utc[24];
    snprintf(clock, sizeof(clock), "%02u:%02u:%02u",
             unsigned((local / 3600) % 24), unsigned((local / 60) % 60),
             unsigned(local % 60));
    snprintf(utc, sizeof(utc), "%llu", (unsigned long long)seconds);
    body += ",\"time\":" + quote(clock) + ",\"utc\":" + utc +
            ",\"offset\":" + String(d.offset);
  }
  if (full && d.weatherValid)
    body += ",\"city\":" + quote(d.city) +
            ",\"temperature\":" + String(d.temperature) +
            ",\"humidity\":" + String(d.humidity) +
            ",\"condition\":" + String(d.condition) +
            ",\"observed\":" + String(d.observed) +
            ",\"expires\":" + String(d.expires) +
            ",\"weather_stale\":" + (d.stale(now) ? "true" : "false");
  char autoState[256];  // worst case ~230 bytes with a 48-char city
  autoSyncStatus(autoState, sizeof(autoState), full);
  body += String(",\"auto\":") + autoState;
  char ble[192];
  companionDiagnostics(ble, sizeof(ble));
  body += ",\"photo\":" + quote(companionPhotoStatus()) + ",\"ble\":" + ble + "}";
  json(200, body);
}
}  // namespace
void webSyncBegin() {
  const char* headers[] = {"X-Keychain-Pin", "Origin", "X-Update-Key",
                           "X-Firmware-MD5"};
  web.collectHeaders(headers, 4);
  web.on("/api/update", HTTP_POST, updateFinish, updateUpload);
  web.on("/", HTTP_GET, [] {
    web.sendHeader("Cache-Control", "no-store");
    web.sendHeader("X-Frame-Options", "DENY");
    web.send_P(200, "text/html; charset=utf-8", kWebPage);
  });
  web.on("/api/status", HTTP_GET, status);
  web.on("/api/time", HTTP_POST, [] {
    if (!authorize()) return;
    int64_t utc, offset;
    if (!number("utc", utc) || !number("offset", offset) || utc < 0 ||
        offset < -840 || offset > 840 ||
        companionSetTime(uint64_t(utc), int(offset))) {
      json(400, "{\"error\":\"Invalid time or timezone.\"}");
      return;
    }
    json(200, "{\"ok\":true,\"type\":\"time\"}");
  });
  // v0.5.0: city + timezone for the automatic refresh (needs the OLED code).
  web.on("/api/settings", HTTP_POST, [] {
    if (!authorize()) return;
    int64_t offset;
    const String city = web.arg("city"), lat = web.arg("lat"), lon = web.arg("lon");
    char* endLat = nullptr;
    char* endLon = nullptr;
    const double la = strtod(lat.c_str(), &endLat), lo = strtod(lon.c_str(), &endLon);
    if (!number("offset", offset) || !lat.length() || !lon.length() ||
        lat.length() > 16 || lon.length() > 16 || *endLat || *endLon ||
        city.length() > 48 || offset < -840 || offset > 840 ||
        !autoSyncSaveSettings(city.c_str(), la, lo, int(offset))) {
      json(400, "{\"error\":\"Invalid city or timezone.\"}");
      return;
    }
    json(200, "{\"ok\":true,\"type\":\"settings\"}");
  });
  web.on("/api/weather", HTTP_POST, [] {
    if (!authorize()) return;
    int64_t t, h, c, o, e;
    if (!number("temperature", t) || !number("humidity", h) ||
        !number("condition", c) || !number("observed", o) ||
        !number("expires", e) || t < -1000 || t > 1000 || h < 0 || h > 100 ||
        c < 0 || c > 99 || o < 0 || o > UINT32_MAX || e < 0 || e > UINT32_MAX ||
        !web.hasArg("city") || web.arg("city").length() > 48 ||
        companionSetWeather(int(t), int(h), int(c), uint32_t(o), uint32_t(e),
                            web.arg("city").c_str())) {
      json(400,
           "{\"error\":\"Invalid weather data, or the time is not "
           "synced yet.\"}");
      return;
    }
    json(200, "{\"ok\":true,\"type\":\"weather\"}");
  });
  web.onNotFound([] { json(404, "{\"error\":\"Not found.\"}"); });
}
void webSyncPoll() {
  if (WiFi.status() != WL_CONNECTED) {
    if (started) {
      web.stop();
      started = false;
    }
    return;
  }
  if (!started) {
    web.begin();
    started = true;
    Serial.printf(
        "WEB: http://%s/ or http://%s.local/ (auto refresh on; hold GPIO7 3s "
        "for the settings code)\n",
        WiFi.localIP().toString().c_str(), provisioning::kOtaHostname);
  }
  web.handleClient();
  if (restartAt && int32_t(millis() - restartAt) >= 0) ESP.restart();
}
