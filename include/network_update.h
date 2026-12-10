#pragma once
#include <stddef.h>
void networkUpdateBegin();
void networkUpdatePoll();
// Returns the current LAN address, or false while Wi-Fi is disconnected.
bool networkSyncAddress(char* address, size_t size);
