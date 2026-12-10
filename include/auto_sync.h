#pragma once
#include <stddef.h>
#include <stdint.h>

// v0.5.0: the keychain fetches its own time (NTP) and weather (Open-Meteo over
// HTTPS) on the home Wi-Fi. Network work runs in a background task; results are
// committed to the shared data from the Arduino loop in autoSyncPoll().
void autoSyncBegin();
void autoSyncPoll(uint32_t now);
bool autoSyncNtpOk();
// UTC seconds of the last automatic weather commit, 0 if none since boot.
uint32_t autoSyncWeatherAt();
// Short upper-case OLED line describing what the refresh is doing.
const char* autoSyncOledState();
// Saves city + timezone (minutes east of UTC) and refreshes at once.
bool autoSyncSaveSettings(const char* city, double lat, double lon, int offset);
// Saves only the timezone, e.g. from a manual web time sync.
void autoSyncRemember(int offset);
// JSON object for /api/status. City is included only when `full`.
void autoSyncStatus(char* out, size_t size, bool full);
