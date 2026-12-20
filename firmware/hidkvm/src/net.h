// Wi-Fi (station, with a setup access point as fallback), mDNS and the LAN HTTP API.
#pragma once
#include <Arduino.h>

void netInit();
void netLoop();
// Rebuild the executor after the screen size changes.
void netApplyScreen();
// Runs a JSON command from any source (HTTP or serial). Returns HTTP-style status.
int runCommand(const char* json, size_t len, const char* source, String& reply);
