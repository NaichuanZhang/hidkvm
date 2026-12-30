#include "net.h"
#include <Arduino.h>
#include <WiFi.h>
#include <esp_mac.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <ArduinoJson.h>
#include <esp_random.h>
#include "../config.h"
#include "state.h"
#include "store.h"
#include "ui.h"
#include "ble_hid.h"
#include "usb_hid.h"

namespace {

WebServer server(HTTP_PORT);
UsbSink usbSink;
BleSink bleSink;

// Sends each report to the outputs selected by gSettings.output, read per report so a
// change applies to the next step. With both, a step counts as done if either took it.
class RouteSink : public hk::HidSink {
 public:
  bool keyboard(uint8_t mods, const uint8_t keys[6]) override {
    bool a = usb() && usbSink.keyboard(mods, keys), b = ble() && bleSink.keyboard(mods, keys);
    return a || b;
  }
  bool mouseAbs(uint16_t x, uint16_t y) override {
    bool a = usb() && usbSink.mouseAbs(x, y), b = ble() && bleSink.mouseAbs(x, y);
    return a || b;
  }
  bool mouseRel(uint8_t buttons, int8_t dx, int8_t dy, int8_t wheel) override {
    bool a = usb() && usbSink.mouseRel(buttons, dx, dy, wheel), b = ble() && bleSink.mouseRel(buttons, dx, dy, wheel);
    return a || b;
  }
  void sleepMs(uint32_t ms) override { delay(ms); }
  bool cancelled() override { return g.paused; }

 private:
  static bool usb() { return gSettings.output != hk::OUT_BLE; }
  static bool ble() { return gSettings.output != hk::OUT_USB; }
};
RouteSink sink;
hk::Executor* exec = nullptr;
hk::RateLimit cmdLimit(5.0f, 15.0f);    // requests per second, burst (one request can hold 64 steps)
hk::RateLimit authLimit(0.2f, 5.0f);    // failed logins: 5, then one per 5 s
uint32_t staStartMs = 0;
bool mdnsUp = false;
bool flashPending = false, rebootPending = false;

void clientIp(char* out, size_t cap) {
  hk::copyStr(out, cap, server.client().remoteIP().toString().c_str());
}

void sendJson(int code, const JsonDocument& doc) {
  String s;
  serializeJson(doc, s);
  server.send(code, "application/json", s);
}

void sendErr(int code, const char* msg) {
  JsonDocument d;
  d["ok"] = false;
  d["error"] = msg;
  sendJson(code, d);
}

// Requests a web page could have made: browsers send Origin on every cross-site (and
// same-origin) POST, and a DNS-rebinding page sends its own name as Host. Agents and
// curl send neither, so refusing both costs nothing and keeps web pages out.
bool fromBrowser() {
  return server.hasHeader("Origin") || !hk::hostAllowed(server.header("Host").c_str(), MDNS_NAME);
}

// Every /api route goes through here: browser guard, then the token unless auth is off.
bool authed() {
  g.requests++;
  if (fromBrowser()) { sendErr(403, "browser requests are refused"); return false; }
  if (gSettings.open) return true;
  if (!g.tokenSet) { sendErr(503, "no API token set; provision one over USB serial"); return false; }
  const char* tok = hk::bearer(server.header("Authorization").c_str());
  if (!hk::tokenEquals(gSettings.token.c_str(), tok)) {
    g.authFails++;
    if (!authLimit.allow(millis())) { g.rateLimited++; sendErr(429, "too many failed attempts"); return false; }
    sendErr(401, "bad or missing token");
    return false;
  }
  return true;
}

void handleRoot() {
  server.send(200, "text/plain", "hidkvm " FW_VERSION "\nAPI: /api/status, /api/cmd\n");
}

void handleStatus() {
  if (!authed()) return;
  JsonDocument d;
  d["ok"] = true;
  d["version"] = FW_VERSION;
  d["uptime_ms"] = millis();
  d["paused"] = (bool)g.paused;
  d["busy"] = (bool)g.busy;
  d["auth"] = gSettings.open ? "off" : "token";
  JsonObject u = d["usb"].to<JsonObject>();
  u["mounted"] = (bool)g.usbMounted;
  u["suspended"] = (bool)g.usbSuspended;
  u["protocol"] = g.hidProtocol == 0 ? "boot" : "report";
  u["leds"] = g.leds;
  u["caps_lock"] = (g.leds & 0x02) != 0;
  u["num_lock"] = (g.leds & 0x01) != 0;
  u["kb_reports"] = g.kbReports;
  u["mouse_reports"] = g.mouseReports;
  u["dropped_in_boot"] = g.droppedBoot;
  u["errors"] = g.usbErrors;
  d["output"] = hk::outputName(gSettings.output);
  JsonObject b = d["ble"].to<JsonObject>();
  b["on"] = (bool)g.bleOn;
  b["connected"] = (bool)g.bleConnected;
  b["secure"] = (bool)g.bleSecure;
  b["ready"] = bleReady();
  b["peer"] = g.blePeer;
  b["bonds"] = g.bleBonds;
  b["pairing_s"] = g.blePairUntilMs ? (long)((int32_t)(g.blePairUntilMs - millis()) / 1000) : 0;
  b["reports"] = g.bleReports;
  b["errors"] = g.bleErrors;
  b["rejected"] = g.bleRejected;
  b["disconnects"] = g.bleDrops;
  b["last_reason"] = g.bleLastReason;
  b["held"] = g.bleHeld;
  b["hold_s"] = g.bleHoldUntilMs ? (long)((int32_t)(g.bleHoldUntilMs - millis()) / 1000) : 0;
  b["held_drops"] = g.bleHeldDrops;
  // Least free stack the Bluetooth host task ever had (bytes); near 0 means a crash is close.
  if (TaskHandle_t t = g.bleOn ? xTaskGetHandle("nimble_host") : nullptr) b["stack_free"] = uxTaskGetStackHighWaterMark(t);
  JsonObject n = d["net"].to<JsonObject>();
  n["ssid"] = g.ssid;
  n["ip"] = g.ip;
  n["mac"] = g.mac;
  n["rssi"] = g.rssi;
  n["ap_mode"] = (bool)g.apMode;
  n["requests"] = g.requests;
  n["auth_fails"] = g.authFails;
  n["rate_limited"] = g.rateLimited;
  JsonObject p = d["pointer"].to<JsonObject>();
  p["known"] = (bool)g.hasAbs;
  p["x"] = g.absX;
  p["y"] = g.absY;
  p["screen_w"] = g.screen.w;
  p["screen_h"] = g.screen.h;
  p["scroll_invert"] = gSettings.invertScroll;
  JsonObject s = d["system"].to<JsonObject>();
  s["reset_reason"] = g.resetReason;
  s["free_heap"] = ESP.getFreeHeap();
  s["free_psram"] = ESP.getFreePsram();
  s["temp_c"] = temperatureRead();
  s["display"] = g.displayOk;
  s["touch"] = g.touchOk;
  s["last_error"] = g.lastError;
  JsonObject v = d["target_view"].to<JsonObject>();
  v["w"] = g.viewW;
  v["h"] = g.viewH;
  v["count"] = g.viewCount;
  v["age_ms"] = g.viewCount ? millis() - g.viewAtMs : 0;
  sendJson(200, d);
}

void handleCmd() {
  if (!authed()) return;
  if (!cmdLimit.allow(millis())) { g.rateLimited++; sendErr(429, "rate limited"); return; }
  String body = server.arg("plain");
  char src[16];
  clientIp(src, sizeof src);
  String reply;
  int code = runCommand(body.c_str(), body.length(), src, reply);
  server.send(code, "application/json", reply);
}

void handleLog() {
  if (!authed()) return;
  JsonDocument d;
  d["ok"] = true;
  d["total"] = gLog.total();
  JsonArray a = d["entries"].to<JsonArray>();
  xSemaphoreTake(gLock, portMAX_DELAY);
  for (size_t i = 0; i < gLog.size(); i++) {
    const hk::LogEntry& e = gLog.at(i);
    JsonObject o = a.add<JsonObject>();
    o["at_ms"] = e.atMs;
    o["source"] = e.source;
    o["what"] = e.what;
    o["ok"] = e.ok;
    o["dur_ms"] = e.durMs;
  }
  xSemaphoreGive(gLock);
  sendJson(200, d);
}

void handlePause(bool on) {
  if (!authed()) return;
  g.paused = on;
  if (on && exec) exec->releaseAll();
  char src[16];
  clientIp(src, sizeof src);
  logAction(src, on ? "pause" : "resume", true, 0);
  JsonDocument d;
  d["ok"] = true;
  d["paused"] = on;
  sendJson(200, d);
}

void handleConfig() {
  if (!authed()) return;
  JsonDocument in;
  if (deserializeJson(in, server.arg("plain"))) { sendErr(400, "invalid JSON"); return; }
  if (!in["screen_w"].isNull() || !in["screen_h"].isNull()) {
    long w = in["screen_w"] | 0L, h = in["screen_h"] | 0L;
    if (w < 64 || w > 16384 || h < 64 || h > 16384) { sendErr(400, "screen_w/screen_h must be 64..16384"); return; }
    storeSaveScreen(w, h);
    gSettings.screenW = w;
    gSettings.screenH = h;
    netApplyScreen();
  }
  if (!in["scroll_invert"].isNull()) {
    if (!in["scroll_invert"].is<bool>()) { sendErr(400, "scroll_invert must be true or false"); return; }
    gSettings.invertScroll = in["scroll_invert"].as<bool>();
    storeSaveInvertScroll(gSettings.invertScroll);
    netApplyScreen();
  }
  if (!in["output"].isNull()) {
    uint8_t o;
    if (!in["output"].is<const char*>() || !hk::parseOutput(in["output"].as<const char*>(), o)) {
      sendErr(400, "output must be usb, ble or both");
      return;
    }
    if (exec) exec->releaseAll();  // nothing left held on the output being dropped
    gSettings.output = o;
    storeSaveOutput(o);
    bleInit();
    netApplyScreen();
  }
  JsonDocument d;
  d["ok"] = true;
  d["output"] = hk::outputName(gSettings.output);
  d["screen_w"] = g.screen.w;
  d["screen_h"] = g.screen.h;
  d["scroll_invert"] = gSettings.invertScroll;
  sendJson(200, d);
}

void handleFlashMode() {
  if (!authed()) return;
  logAction("api", "flashmode", true, 0);
  server.send(200, "application/json", "{\"ok\":true,\"rebooting\":\"bootloader\"}");
  flashPending = true;
}

// POST /api/ble {"pair":true,"seconds":120} opens the pairing window; {"forget":true}
// drops every bond (hosts then need "Forget This Device" too); {"disconnect":true,
// "hold_s":300} drops the connected host and keeps it out that long, bond kept.
void handleBle() {
  if (!authed()) return;
  JsonDocument in;
  if (deserializeJson(in, server.arg("plain"))) { sendErr(400, "invalid JSON"); return; }
  if (!g.bleOn) { sendErr(409, "bluetooth is off: set output to ble or both first"); return; }
  if (in["disconnect"] | false) {
    long hold = in["hold_s"] | 300L;
    if (hold < 0 || hold > 3600) { sendErr(400, "hold_s must be 0..3600"); return; }
    if (exec) exec->releaseAll();  // nothing left held on the host being dropped
    bleDisconnect(hold * 1000UL);
    logAction("api", "ble disconnect", true, 0);
  }
  if (in["forget"] | false) { bleForgetAll(); logAction("api", "ble forget", true, 0); }
  if (in["pair"] | false) {
    long sec = in["seconds"] | 120L;
    if (sec < 10 || sec > 600) { sendErr(400, "seconds must be 10..600"); return; }
    bleOpenPairing(sec * 1000UL);
    logAction("api", "ble pair", true, 0);
  }
  JsonDocument d;
  d["ok"] = true;
  d["bonds"] = g.bleBonds;
  d["pairing_s"] = g.blePairUntilMs ? (long)((int32_t)(g.blePairUntilMs - millis()) / 1000) : 0;
  d["held"] = g.bleHeld;
  d["hold_s"] = g.bleHoldUntilMs ? (long)((int32_t)(g.bleHoldUntilMs - millis()) / 1000) : 0;
  sendJson(200, d);
}

void handleReboot() {
  if (!authed()) return;
  server.send(200, "application/json", "{\"ok\":true,\"rebooting\":\"app\"}");
  rebootPending = true;
}

// POST /api/target: a screenshot of the target computer for the target page.
// Body: raw RGB565 little-endian, X-Width * X-Height * 2 bytes (each at most the display size).
// Headers rather than query args, because the web server does not parse args on raw bodies.
// The body is streamed straight into PSRAM, so the token is checked before any byte is kept.
struct { bool accept; size_t want, got; uint16_t w, h; } up;

void handleTargetRaw() {
  HTTPRaw& r = server.raw();
  if (r.status == RAW_START) {
    up = {};
    long w = server.header("X-Width").toInt(), h = server.header("X-Height").toInt();
    bool tokOk = !fromBrowser() && (gSettings.open || (g.tokenSet && hk::tokenEquals(gSettings.token.c_str(), hk::bearer(server.header("Authorization").c_str()))));
    if (!tokOk || !uiViewBack() || w < 1 || h < 1 || w > LCD_W || h > LCD_H) return;
    up.accept = true; up.w = w; up.h = h; up.want = size_t(w) * size_t(h) * 2;
  } else if (r.status == RAW_WRITE && up.accept) {
    if (up.got + r.currentSize <= up.want) memcpy(uiViewBack() + up.got, r.buf, r.currentSize);
    up.got += r.currentSize;
  } else if (r.status == RAW_ABORTED) {
    up.accept = false;
  }
}

void handleTarget() {
  if (!authed()) return;
  if (!cmdLimit.allow(millis())) { g.rateLimited++; sendErr(429, "rate limited"); return; }
  if (!uiViewBack()) { sendErr(503, "target view unavailable (no PSRAM)"); return; }
  long w = server.header("X-Width").toInt(), h = server.header("X-Height").toInt();
  if (w < 1 || h < 1 || w > LCD_W || h > LCD_H) { sendErr(400, "X-Width/X-Height must be 1.." "466"); return; }
  if (!up.accept || up.got != up.want) { sendErr(400, "body must be X-Width * X-Height * 2 bytes of RGB565"); return; }
  uiViewCommit(up.w, up.h);
  if (server.header("X-Show") == "1") uiShowTarget();
  char src[16];
  clientIp(src, sizeof src);
  char what[32];
  snprintf(what, sizeof what, "view %ux%u", up.w, up.h);
  logAction(src, what, true, 0);
  JsonDocument d;
  d["ok"] = true;
  d["w"] = up.w;
  d["h"] = up.h;
  d["count"] = g.viewCount;
  sendJson(200, d);
}

// The UI canvas as a 16-bit BMP (RGB565), so the screen can be checked remotely.
void handleScreen() {
  if (!authed()) return;
  const uint16_t* fb = uiFramebuffer();
  if (!fb) { sendErr(503, "display not running"); return; }
  const uint32_t w = LCD_W, h = LCD_H, row = w * 2, img = row * h, off = 14 + 40 + 12;
  uint8_t hdr[off];
  memset(hdr, 0, sizeof hdr);
  auto u16 = [&](int i, uint16_t v) { hdr[i] = v & 0xFF; hdr[i + 1] = v >> 8; };
  auto u32 = [&](int i, uint32_t v) { for (int k = 0; k < 4; k++) hdr[i + k] = (v >> (8 * k)) & 0xFF; };
  hdr[0] = 'B'; hdr[1] = 'M';
  u32(2, off + img); u32(10, off);
  u32(14, 40); u32(18, w); u32(22, h); u16(26, 1); u16(28, 16); u32(30, 3); u32(34, img);
  u32(54, 0xF800); u32(58, 0x07E0); u32(62, 0x001F);
  g.uiFrozen = true;
  delay(30);  // let a redraw in progress finish
  server.setContentLength(off + img);
  server.send(200, "image/bmp", "");
  server.sendContent((const char*)hdr, off);
  static uint8_t buf[LCD_W * 2 * 16];
  for (int32_t y = int32_t(h) - 1; y >= 0;) {
    int n = 0;
    while (n < 16 && y >= 0) { memcpy(buf + n * row, fb + y * w, row); n++; y--; }
    server.sendContent((const char*)buf, n * row);
  }
  g.uiFrozen = false;
}

void startAp() {
  if (g.apMode) return;
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_STA);  // WiFi.macAddress() is zero until the radio starts
  snprintf(g.apSsid, sizeof g.apSsid, "hidkvm-%02X%02X", mac[4], mac[5]);
  const char* alphabet = "abcdefghjkmnpqrstuvwxyz23456789";
  for (int i = 0; i < 10; i++) g.apPass[i] = alphabet[esp_random() % 31];
  g.apPass[10] = 0;
  WiFi.mode(gSettings.ssid.length() ? WIFI_AP_STA : WIFI_AP);
  WiFi.softAP(g.apSsid, g.apPass);
  g.apMode = true;
  Serial.printf("[net] setup access point %s up at %s (password on screen)\n", g.apSsid, WiFi.softAPIP().toString().c_str());
}

}  // namespace

int runCommand(const char* json, size_t len, const char* source, String& reply) {
  JsonDocument d;
  if (g.paused) {
    d["ok"] = false; d["error"] = "paused (BOOT button or /api/pause)";
    serializeJson(d, reply);
    logAction(source, "rejected: paused", false, 0);
    return 423;
  }
  if (g.busy) {
    d["ok"] = false; d["error"] = "busy";
    serializeJson(d, reply);
    return 409;
  }
  std::vector<hk::Action> actions;
  std::string err;
  if (!hk::parseRequest(json, len, g.screen, actions, err)) {
    d["ok"] = false; d["error"] = err.c_str();
    serializeJson(d, reply);
    logAction(source, "rejected: bad request", false, 0);
    return 400;
  }
  std::string what = hk::summarize(actions[0]);
  if (actions.size() > 1) what += " +" + std::to_string(actions.size() - 1);
  g.busy = true;
  hk::copyStr(g.busyWhat, sizeof g.busyWhat, what.c_str());
  uint32_t t0 = millis();
  hk::RunResult r = exec->run(actions);
  uint32_t dur = millis() - t0;
  g.busy = false;
  g.lastDurMs = dur;
  g.lastReqAtMs = millis();
  hk::copyStr(g.lastClient, sizeof g.lastClient, source);
  logAction(source, what.c_str(), r.ok, dur);
  d["ok"] = r.ok;
  d["done"] = r.done;
  d["steps"] = actions.size();
  d["ms"] = dur;
  if (!r.ok) { d["error"] = r.err.c_str(); setError(r.err.c_str()); }
  serializeJson(d, reply);
  return r.ok ? 200 : (r.err.find("paused") != std::string::npos ? 423 : 503);
}

void netApplyScreen() {
  g.screen.w = gSettings.screenW;
  g.screen.h = gSettings.screenH;
  delete exec;
  hk::Host host;
  host.invertScroll = gSettings.invertScroll;
  hk::Timing t;
  // A BLE connection event comes every 15-30 ms, so two notches 20 ms apart can land in
  // one event and macOS merges them into one accelerated scroll. Space them out.
  if (gSettings.output != hk::OUT_USB) t.scrollGapMs = 45;
  exec = new hk::Executor(sink, g.screen, t, host);
}

void netInit() {
  netApplyScreen();
  WiFi.persistent(false);
  WiFi.setHostname(MDNS_NAME);
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_STA);  // WiFi.macAddress() is zero until the radio starts
  snprintf(g.mac, sizeof g.mac, "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  if (gSettings.ssid.length()) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(gSettings.ssid.c_str(), gSettings.psk.c_str());
    hk::copyStr(g.ssid, sizeof g.ssid, gSettings.ssid.c_str());
    Serial.printf("[net] joining %s\n", g.ssid);
  } else {
    startAp();
  }
  staStartMs = millis();

  const char* hdrs[] = {"Authorization", "X-Width", "X-Height", "X-Show", "Origin", "Host"};
  server.collectHeaders(hdrs, 6);
  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/api/cmd", HTTP_POST, handleCmd);
  server.on("/api/log", HTTP_GET, handleLog);
  server.on("/api/pause", HTTP_POST, [] { handlePause(true); });
  server.on("/api/resume", HTTP_POST, [] { handlePause(false); });
  server.on("/api/config", HTTP_POST, handleConfig);
  server.on("/api/flashmode", HTTP_POST, handleFlashMode);
  server.on("/api/reboot", HTTP_POST, handleReboot);
  server.on("/api/ble", HTTP_POST, handleBle);
  server.on("/api/screen.bmp", HTTP_GET, handleScreen);
  server.on("/api/target", HTTP_POST, handleTarget, handleTargetRaw);
  server.onNotFound([] { sendErr(404, "not found"); });
  server.begin();
}

void netLoop() {
  server.handleClient();

  bool up = WiFi.status() == WL_CONNECTED;
  if (up != g.wifiUp) {
    g.wifiUp = up;
    if (up) {
      hk::copyStr(g.ip, sizeof g.ip, WiFi.localIP().toString().c_str());
      Serial.printf("[net] connected, ip %s\n", g.ip);
      if (!mdnsUp && MDNS.begin(MDNS_NAME)) { MDNS.addService("http", "tcp", HTTP_PORT); mdnsUp = true; }
    } else {
      hk::copyStr(g.ip, sizeof g.ip, g.apMode ? WiFi.softAPIP().toString().c_str() : "0.0.0.0");
      Serial.println("[net] disconnected");
    }
  }
  if (up) g.rssi = WiFi.RSSI();
  if (!up && !g.apMode && millis() - staStartMs > WIFI_AP_FALLBACK_MS) {
    startAp();
    if (!g.wifiUp) hk::copyStr(g.ip, sizeof g.ip, WiFi.softAPIP().toString().c_str());
  }

  if (g.releaseReq && !g.busy) { g.releaseReq = false; if (exec) exec->releaseAll(); }

  if (flashPending) { flashPending = false; delay(100); rebootToBootloader(); }
  if (rebootPending) { rebootPending = false; delay(200); ESP.restart(); }
}
