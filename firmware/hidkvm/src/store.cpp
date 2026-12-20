#include "store.h"
#include <Preferences.h>

static const char* NS = "hidkvm";

void storeLoad(Settings& s) {
  Preferences p;
  p.begin(NS, true);
  s.ssid = p.getString("ssid", "");
  s.psk = p.getString("psk", "");
  s.token = p.getString("token", "");
  s.screenW = p.getInt("sw", 1920);
  s.screenH = p.getInt("sh", 1080);
  s.open = p.getBool("open", false);
  s.invertScroll = p.getBool("inv", false);
  s.output = p.getUChar("out", 0);
  if (s.output > 2) s.output = 0;
  p.end();
}

void storeSaveWifi(const String& ssid, const String& psk) {
  Preferences p;
  p.begin(NS, false);
  p.putString("ssid", ssid);
  p.putString("psk", psk);
  p.end();
}

void storeSaveToken(const String& token) {
  Preferences p;
  p.begin(NS, false);
  p.putString("token", token);
  p.end();
}

void storeSaveScreen(int32_t w, int32_t h) {
  Preferences p;
  p.begin(NS, false);
  p.putInt("sw", w);
  p.putInt("sh", h);
  p.end();
}

void storeSaveOpen(bool open) {
  Preferences p;
  p.begin(NS, false);
  p.putBool("open", open);
  p.end();
}

void storeSaveInvertScroll(bool on) {
  Preferences p;
  p.begin(NS, false);
  p.putBool("inv", on);
  p.end();
}

void storeSaveOutput(uint8_t out) {
  Preferences p;
  p.begin(NS, false);
  p.putUChar("out", out);
  p.end();
}

void storeErase() {
  Preferences p;
  p.begin(NS, false);
  p.clear();
  p.end();
}
