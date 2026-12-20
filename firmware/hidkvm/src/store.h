// Settings in NVS. Secrets (Wi-Fi password, API token) live only here, never in
// the firmware image or the repo; set them over the USB serial console.
#pragma once
#include <Arduino.h>

struct Settings {
  String ssid, psk, token;
  int32_t screenW = 1920, screenH = 1080;
  bool open = false;          // no token required (LAN/tailnet-only use); set over USB serial
  bool invertScroll = false;  // macOS natural scrolling
  uint8_t output = 0;         // hk::Output: 0 usb, 1 ble, 2 both
};

extern Settings gSettings;

void storeLoad(Settings& s);
void storeSaveWifi(const String& ssid, const String& psk);
void storeSaveToken(const String& token);
void storeSaveScreen(int32_t w, int32_t h);
void storeSaveOpen(bool open);
void storeSaveInvertScroll(bool on);
void storeSaveOutput(uint8_t out);
void storeErase();
