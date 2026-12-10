#include "network_update.h"

#include <Arduino.h>
#include <ArduinoOTA.h>
#include <WiFi.h>

#include "companion.h"
#include "keychain_private.h"

namespace {
bool otaReady = false;
uint32_t lastReconnect = 0;
}  // namespace

bool networkSyncAddress(char* address, size_t size) {
  if (!size) return false;
  address[0] = '\0';
  if (WiFi.status() != WL_CONNECTED) return false;
  const IPAddress ip = WiFi.localIP();
  if (ip == IPAddress(0, 0, 0, 0)) return false;
  snprintf(address, size, "%u.%u.%u.%u", unsigned(ip[0]), unsigned(ip[1]),
           unsigned(ip[2]), unsigned(ip[3]));
  return true;
}

void networkUpdateBegin() {
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(provisioning::kOtaHostname);
  WiFi.setAutoReconnect(true);
  ArduinoOTA.setHostname(provisioning::kOtaHostname);
  ArduinoOTA.setPasswordHash(provisioning::kOtaPasswordHash);
  ArduinoOTA.onStart([]() {
    companionSuspend(true);
    Serial.println(
        "OTA: updating; keep power connected (timer/input paused during "
        "transfer)");
  });
  ArduinoOTA.onEnd([]() { Serial.println("OTA: verified; rebooting"); });
  ArduinoOTA.onError([](ota_error_t error) {
    companionSuspend(false);
    Serial.printf("OTA: failed (%u); retry or recover over USB\n",
                  unsigned(error));
  });
  WiFi.begin(provisioning::kWifiSsid, provisioning::kWifiPassword);
  lastReconnect = millis();
  Serial.printf("Wi-Fi: connecting asynchronously; OTA hostname %s.local\n",
                provisioning::kOtaHostname);
}

void networkUpdatePoll() {
  if (WiFi.status() == WL_CONNECTED) {
    if (!otaReady) {
      ArduinoOTA.begin();
      otaReady = true;
      Serial.printf("Wi-Fi: IP=%s; MAC=%s; OTA=%s.local:3232; firmware=%s\n",
                    WiFi.localIP().toString().c_str(),
                    WiFi.macAddress().c_str(), provisioning::kOtaHostname, companion::kVersion);
    }
    ArduinoOTA.handle();
  } else {
    if (otaReady) {
      ArduinoOTA.end();
      otaReady = false;
      Serial.println("Wi-Fi: disconnected; reconnecting");
    }
    if (uint32_t(millis() - lastReconnect) >= 15000) {
      lastReconnect = millis();
      WiFi.reconnect();
    }
  }
}
