#include "ui.h"
#include <Arduino.h>
#include <Wire.h>
#include <Arduino_GFX_Library.h>
#include <math.h>
#include "../config.h"
#include "state.h"
#include "store.h"

namespace {

const uint16_t C_BG = 0x0000, C_FG = 0xFFFF, C_DIM = 0x8410, C_OK = 0x07E0, C_BAD = 0xF800,
               C_WARN = 0xFD20, C_BUSY = 0xFFE0, C_ACC = 0x07FF, C_FAINT = 0x2104;
const int CX = LCD_W / 2, CY = LCD_H / 2, R = LCD_W / 2;
const int NPAGES = 7;
const char* PAGE_NAMES[NPAGES] = {"hidkvm", "network", "usb", "activity", "pointer", "target", "system"};
const int PAGE_TARGET = 5;

Arduino_DataBus* bus = nullptr;
Arduino_CO5300* panel = nullptr;
Arduino_Canvas* gfx = nullptr;
volatile int page = 0;
uint16_t* viewFront = nullptr;  // shown by the target page (guarded by gLock)
uint16_t* viewBack = nullptr;   // filled by the API
uint32_t lastTouchMs = 0;
uint8_t brightness = 0;

// ---- input ----

bool tpRead(int& x, int& y) {
  Wire.beginTransmission(TP_ADDR);
  Wire.write(0x02);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(TP_ADDR, 5) != 5) return false;
  uint8_t n = Wire.read(), xh = Wire.read(), xl = Wire.read(), yh = Wire.read(), yl = Wire.read();
  if ((n & 0x0F) == 0) return false;
  x = ((xh & 0x0F) << 8) | xl;
  y = ((yh & 0x0F) << 8) | yl;
  return true;
}

void nextPage(int d) {
  page = (page + d + NPAGES) % NPAGES;
}

void pollInput() {
  static bool down = false;
  static int x0 = 0, lx = 0;
  static uint32_t t0 = 0;
  int x, y;
  bool now = g.touchOk && tpRead(x, y);
  if (now) {
    if (!down) { down = true; x0 = x; t0 = millis(); }
    lx = x;
    lastTouchMs = millis();
  } else if (down) {
    down = false;
    int dx = lx - x0;
    if (dx > 80) nextPage(-1);
    else if (dx < -80 || millis() - t0 < 500) nextPage(1);
  }

  static bool bdown = false;
  static uint32_t bt0 = 0;
  bool b = digitalRead(PIN_BOOT) == LOW;
  if (b && !bdown) { bdown = true; bt0 = millis(); }
  if (!b && bdown) {
    bdown = false;
    uint32_t held = millis() - bt0;
    lastTouchMs = millis();
    if (held >= 600) nextPage(1);
    else if (held >= 30) {
      g.paused = !g.paused;
      if (g.paused) g.releaseReq = true;
      logAction("button", g.paused ? "pause" : "resume", true, 0);
    }
  }
}

// ---- drawing helpers ----

int halfWidthAt(int y) {
  int dy = y - CY;
  int v = R * R - dy * dy;
  return v > 0 ? int(sqrtf(float(v))) - 14 : 0;
}

void text(int y, const char* s, uint16_t col, int size = 2, bool center = true) {
  gfx->setTextSize(size);
  gfx->setTextColor(col);
  int cw = 6 * size;
  int maxc = (2 * halfWidthAt(y + 4 * size)) / cw;
  char buf[48];
  snprintf(buf, sizeof buf, "%.*s", maxc > 0 ? (maxc < 47 ? maxc : 47) : 0, s);
  int w = int(strlen(buf)) * cw;
  int x = center ? CX - w / 2 : CX - halfWidthAt(y + 4 * size);
  gfx->setCursor(x, y);
  gfx->print(buf);
}

// "label  value" row at a fixed left edge that stays inside the circle for y in 90..380.
const int ROW_X = CX - 165, ROW_CHARS = 27;
int row(int y, const char* label, const char* value, uint16_t vcol = C_FG) {
  gfx->setTextSize(2);
  gfx->setCursor(ROW_X, y);
  gfx->setTextColor(C_DIM);
  char lab[16];
  snprintf(lab, sizeof lab, "%-7.7s", label);
  gfx->print(lab);
  gfx->setTextColor(vcol);
  char v[48];
  snprintf(v, sizeof v, "%.*s", ROW_CHARS - 7, value);
  gfx->print(v);
  return y + 24;
}

const char* usbState(uint16_t& col) {
  if (!g.usbMounted) { col = C_BAD; return "unplugged"; }
  if (g.usbSuspended) { col = C_WARN; return "host asleep"; }
  if (g.hidProtocol == 0) { col = C_ACC; return "BIOS (boot)"; }
  col = C_OK;
  return "connected";
}

void fmtAgo(char* out, size_t cap, uint32_t atMs) {
  uint32_t s = (millis() - atMs) / 1000;
  if (s < 60) snprintf(out, cap, "%lus", (unsigned long)s);
  else if (s < 3600) snprintf(out, cap, "%lum", (unsigned long)(s / 60));
  else snprintf(out, cap, "%luh", (unsigned long)(s / 3600));
}

// ---- pages ----

void pageOverview() {
  const char* word;
  uint16_t col;
  if (g.paused) { word = "PAUSED"; col = C_BAD; }
  else if (g.busy) { word = "BUSY"; col = C_BUSY; }
  else if (!g.usbMounted) { word = "NO USB"; col = C_WARN; }
  else if (!g.wifiUp && !g.apMode) { word = "NO WIFI"; col = C_WARN; }
  else { word = "READY"; col = C_OK; }
  text(110, word, col, 5);
  char b[48];
  int y = 180;
  uint16_t uc;
  const char* us = usbState(uc);
  y = row(y, "usb", us, uc);
  if (g.wifiUp) snprintf(b, sizeof b, "%s", g.ip);
  else if (g.apMode) snprintf(b, sizeof b, "AP %s", g.apSsid);
  else snprintf(b, sizeof b, "joining...");
  y = row(y, "ip", b, g.wifiUp ? C_FG : C_WARN);
  snprintf(b, sizeof b, "%s %ddBm", g.ssid[0] ? g.ssid : "-", (int)g.rssi);
  y = row(y, "wifi", b);
  if (gSettings.open) y = row(y, "auth", "off (LAN open)", C_WARN);
  else y = row(y, "token", g.tokenSet ? "set" : "MISSING", g.tokenSet ? C_OK : C_BAD);
  if (g.busy) y = row(y, "doing", g.busyWhat, C_BUSY);
  else {
    xSemaphoreTake(gLock, portMAX_DELAY);
    if (gLog.size()) {
      const hk::LogEntry& e = gLog.at(gLog.size() - 1);
      snprintf(b, sizeof b, "%s %s", e.ok ? "+" : "x", e.what);
      xSemaphoreGive(gLock);
      y = row(y, "last", b, e.ok ? C_FG : C_BAD);
    } else {
      xSemaphoreGive(gLock);
      y = row(y, "last", "-");
    }
  }
  if (g.lastError[0]) row(y, "error", g.lastError, C_BAD);
}

void pageNetwork() {
  char b[48];
  int y = 100;
  y = row(y, "state", g.wifiUp ? "connected" : (g.apMode ? "setup AP" : "joining"), g.wifiUp ? C_OK : C_WARN);
  y = row(y, "ssid", g.ssid[0] ? g.ssid : "(none)");
  y = row(y, "ip", g.ip);
  y = row(y, "mac", g.mac);
  snprintf(b, sizeof b, "%d dBm", (int)g.rssi);
  y = row(y, "rssi", b, g.rssi > -67 ? C_OK : g.rssi > -80 ? C_WARN : C_BAD);
  y = row(y, "mdns", MDNS_NAME ".local");
  if (g.apMode) {
    y = row(y, "ap", g.apSsid, C_ACC);
    y = row(y, "ap pw", g.apPass, C_ACC);
  }
  snprintf(b, sizeof b, "%lu ok", (unsigned long)g.requests);
  y = row(y, "reqs", b);
  snprintf(b, sizeof b, "%lu auth, %lu rate", (unsigned long)g.authFails, (unsigned long)g.rateLimited);
  y = row(y, "denied", b, (g.authFails || g.rateLimited) ? C_WARN : C_FG);
  y = row(y, "client", g.lastClient);
}

void pageUsb() {
  char b[48];
  int y = 100;
  uint16_t uc;
  y = row(y, "state", usbState(uc), uc);
  y = row(y, "proto", g.hidProtocol == 0 ? "boot (BIOS)" : "report (OS)");
  snprintf(b, sizeof b, "%s %s %s", (g.leds & 1) ? "NUM" : "num", (g.leds & 2) ? "CAPS" : "caps", (g.leds & 4) ? "SCRL" : "scrl");
  y = row(y, "leds", b, (g.leds & 2) ? C_WARN : C_FG);
  snprintf(b, sizeof b, "%lu", (unsigned long)g.kbReports);
  y = row(y, "kbd", b);
  snprintf(b, sizeof b, "%lu", (unsigned long)g.mouseReports);
  y = row(y, "mouse", b);
  snprintf(b, sizeof b, "%lu", (unsigned long)g.droppedBoot);
  y = row(y, "bootdrp", b);
  snprintf(b, sizeof b, "%lu", (unsigned long)g.usbErrors);
  y = row(y, "errors", b, g.usbErrors ? C_WARN : C_FG);
  y = row(y, "output", hk::outputName(gSettings.output), gSettings.output == hk::OUT_USB ? C_FG : C_OK);
  if (g.blePairUntilMs) snprintf(b, sizeof b, "PAIRING %lds", (long)((int32_t)(g.blePairUntilMs - millis()) / 1000));
  else snprintf(b, sizeof b, "%s %u bond", !g.bleOn ? "off" : g.bleSecure ? "linked" : g.bleConnected ? "auth.." : "idle",
                (unsigned)g.bleBonds);
  row(y, "ble", b, g.blePairUntilMs ? C_WARN : g.bleSecure ? C_OK : C_FG);
}

void pageActivity() {
  char b[64], ago[8];
  xSemaphoreTake(gLock, portMAX_DELAY);
  size_t n = gLog.size();
  int y = 96;
  if (!n) text(200, "no commands yet", C_DIM);
  for (size_t i = 0; i < n && i < 11; i++) {
    const hk::LogEntry& e = gLog.at(n - 1 - i);
    fmtAgo(ago, sizeof ago, e.atMs);
    snprintf(b, sizeof b, "%4s %s %s", ago, e.ok ? "+" : "x", e.what);
    text(y, b, e.ok ? C_FG : C_BAD, 2, false);
    y += 26;
  }
  snprintf(b, sizeof b, "%lu total", (unsigned long)gLog.total());
  xSemaphoreGive(gLock);
  text(392, b, C_DIM);
}

void pagePointer() {
  // The target screen, scaled to fit inside the circle, with the last absolute position.
  float aspect = g.screen.h > 0 ? float(g.screen.w) / float(g.screen.h) : 16.0f / 9.0f;
  int bw = 300, bh = int(bw / aspect);
  if (bh > 200) { bh = 200; bw = int(bh * aspect); }
  int x0 = CX - bw / 2, y0 = CY - bh / 2 - 10;
  gfx->drawRect(x0, y0, bw, bh, C_DIM);
  char b[48];
  if (g.hasAbs) {
    int px = x0 + int(uint32_t(g.absX) * uint32_t(bw - 1) / 32767u);
    int py = y0 + int(uint32_t(g.absY) * uint32_t(bh - 1) / 32767u);
    gfx->fillCircle(px, py, 6, C_ACC);
    long sx = long(uint32_t(g.absX) * uint32_t(g.screen.w - 1) / 32767u);
    long sy = long(uint32_t(g.absY) * uint32_t(g.screen.h - 1) / 32767u);
    snprintf(b, sizeof b, "%ld, %ld px", sx, sy);
    text(y0 + bh + 16, b, C_ACC);
  } else {
    text(CY - 18, "position unknown", C_DIM);
  }
  snprintf(b, sizeof b, "screen %ldx%ld", long(g.screen.w), long(g.screen.h));
  text(y0 - 30, b, C_DIM);
}

void pageTarget() {
  char b[48];
  xSemaphoreTake(gLock, portMAX_DELAY);
  int w = g.viewW, h = g.viewH;
  if (!viewFront || !w || !h) {
    xSemaphoreGive(gLock);
    text(CY - 30, "no screenshot yet", C_DIM);
    text(CY + 4, "POST /api/target", C_DIM, 2);
    return;
  }
  int x0 = CX - w / 2, y0 = CY - h / 2;
  gfx->draw16bitRGBBitmap(x0, y0, viewFront, w, h);
  xSemaphoreGive(gLock);
  gfx->drawRect(x0 - 1, y0 - 1, w + 2, h + 2, C_FAINT);
  if (g.hasAbs) {  // where the pointer was last put, on top of the picture
    int px = x0 + int(uint32_t(g.absX) * uint32_t(w - 1) / 32767u);
    int py = y0 + int(uint32_t(g.absY) * uint32_t(h - 1) / 32767u);
    gfx->drawFastHLine(px - 9, py, 19, C_BAD);
    gfx->drawFastVLine(px, py - 9, 19, C_BAD);
    gfx->drawCircle(px, py, 5, C_BAD);
  }
  char ago[8];
  fmtAgo(ago, sizeof ago, g.viewAtMs);
  snprintf(b, sizeof b, "%dx%d  %s ago  #%lu", w, h, ago, (unsigned long)g.viewCount);
  text(y0 + h + 14 < 400 ? y0 + h + 14 : 400, b, C_DIM, 2);
}

void pageSystem() {
  char b[48];
  int y = 100;
  y = row(y, "fw", FW_VERSION " " __DATE__);
  uint32_t s = millis() / 1000;
  snprintf(b, sizeof b, "%lud %02lu:%02lu:%02lu", (unsigned long)(s / 86400), (unsigned long)(s / 3600 % 24), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
  y = row(y, "uptime", b);
  snprintf(b, sizeof b, "%d", g.resetReason);
  y = row(y, "reset", b);
  snprintf(b, sizeof b, "%lu KB", (unsigned long)(ESP.getFreeHeap() / 1024));
  y = row(y, "heap", b);
  snprintf(b, sizeof b, "%lu KB", (unsigned long)(ESP.getFreePsram() / 1024));
  y = row(y, "psram", b);
  snprintf(b, sizeof b, "%.1f C", temperatureRead());
  y = row(y, "temp", b);
  y = row(y, "touch", g.touchOk ? "ok" : "not found", g.touchOk ? C_OK : C_WARN);
  if (gSettings.open) y = row(y, "auth", "off (LAN open)", C_WARN);
  else y = row(y, "token", g.tokenSet ? "set" : "MISSING", g.tokenSet ? C_OK : C_BAD);
  row(y, "error", g.lastError[0] ? g.lastError : "none", g.lastError[0] ? C_BAD : C_FG);
}

void draw() {
  gfx->fillScreen(C_BG);
  int p = page;
  text(48, PAGE_NAMES[p], C_ACC, 3);
  switch (p) {
    case 0: pageOverview(); break;
    case 1: pageNetwork(); break;
    case 2: pageUsb(); break;
    case 3: pageActivity(); break;
    case 4: pagePointer(); break;
    case 5: pageTarget(); break;
    case 6: pageSystem(); break;
  }
  for (int i = 0; i < NPAGES; i++) {
    int x = CX - (NPAGES - 1) * 9 + i * 18;
    if (i == p) gfx->fillCircle(x, 432, 5, C_FG); else gfx->drawCircle(x, 432, 4, C_DIM);
  }
  if (g.paused) for (int t = 0; t < 6; t++) gfx->drawCircle(CX, CY, R - 2 - t, C_BAD);
  gfx->flush();
}

void uiTask(void*) {
  uint32_t lastDraw = 0;
  for (;;) {
    pollInput();
    uint32_t now = millis();
    uint32_t idle = now - (g.lastActivityMs > lastTouchMs ? g.lastActivityMs : lastTouchMs);
    uint8_t want = (idle > UI_DIM_AFTER_MS && !g.paused) ? 20 : 200;
    if (want != brightness) { panel->setBrightness(want); brightness = want; }
    if (now - lastDraw >= 250 && !g.uiFrozen) { draw(); lastDraw = now; }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

}  // namespace

void uiInit() {
  pinMode(PIN_BOOT, INPUT_PULLUP);
  bus = new Arduino_ESP32QSPI(PIN_LCD_CS, PIN_LCD_SCK, PIN_LCD_D0, PIN_LCD_D1, PIN_LCD_D2, PIN_LCD_D3);
  panel = new Arduino_CO5300(bus, PIN_LCD_RST, 0, LCD_W, LCD_H, LCD_COL_OFFSET, 0, LCD_COL_OFFSET, 0);
  gfx = new Arduino_Canvas(LCD_W, LCD_H, panel);
  g.displayOk = gfx->begin();
  if (!g.displayOk) { setError("display init failed"); return; }
  gfx->fillScreen(C_BG);
  gfx->flush();

  pinMode(PIN_TP_RST, OUTPUT);
  digitalWrite(PIN_TP_RST, LOW);
  delay(10);
  digitalWrite(PIN_TP_RST, HIGH);
  delay(50);
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, 400000);
  Wire.beginTransmission(TP_ADDR);
  g.touchOk = Wire.endTransmission() == 0;

  size_t vb = size_t(LCD_W) * LCD_H * 2;
  viewFront = (uint16_t*)ps_malloc(vb);
  viewBack = (uint16_t*)ps_malloc(vb);
  if (!viewFront || !viewBack) { free(viewFront); free(viewBack); viewFront = viewBack = nullptr; setError("no PSRAM for target view"); }

  xTaskCreatePinnedToCore(uiTask, "ui", 8192, nullptr, 1, nullptr, 0);
}

const uint16_t* uiFramebuffer() { return gfx && g.displayOk ? gfx->getFramebuffer() : nullptr; }
int uiPage() { return page; }

uint8_t* uiViewBack() { return (uint8_t*)viewBack; }
void uiViewCommit(uint16_t w, uint16_t h) {
  if (!viewBack) return;
  xSemaphoreTake(gLock, portMAX_DELAY);
  uint16_t* t = viewFront; viewFront = viewBack; viewBack = t;
  g.viewW = w; g.viewH = h; g.viewAtMs = millis(); g.viewCount++;
  xSemaphoreGive(gLock);
}
void uiShowTarget() { page = PAGE_TARGET; lastTouchMs = millis(); }
