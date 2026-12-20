// hidkvm: an ESP32-S3 that is a real USB keyboard + mouse, driven over the LAN.
// See README.md. Build settings live in ../../scripts/build.sh.
#include <Arduino.h>
#include <esp_system.h>
#include "config.h"
#include "src/console.h"
#include "src/net.h"
#include "src/state.h"
#include "src/store.h"
#include "src/ui.h"
#include "src/ble_hid.h"
#include "src/usb_hid.h"

Status g;
hk::Ring<16> gLog;
SemaphoreHandle_t gLock;
Settings gSettings;

void logAction(const char* source, const char* what, bool ok, uint32_t durMs) {
  hk::LogEntry e;
  e.atMs = millis();
  hk::copyStr(e.source, sizeof e.source, source);
  hk::copyStr(e.what, sizeof e.what, what);
  e.ok = ok;
  e.durMs = durMs;
  xSemaphoreTake(gLock, portMAX_DELAY);
  gLog.push(e);
  xSemaphoreGive(gLock);
  g.lastActivityMs = millis();
}

void setError(const char* msg) { hk::copyStr(g.lastError, sizeof g.lastError, msg); }

void setup() {
  gLock = xSemaphoreCreateMutex();
  g.resetReason = (int)esp_reset_reason();
  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, HIGH);
  usbInit();
  Serial.begin(115200);
  storeLoad(gSettings);
  g.tokenSet = gSettings.token.length() >= 16;
  uiInit();
  netInit();
  bleInit();
  Serial.printf("[hidkvm] %s ready (reset reason %d)\n", FW_VERSION, g.resetReason);
  digitalWrite(PIN_LED, LOW);
}

void loop() {
  netLoop();
  consoleLoop();
  usbPoll();
  blePoll();
  delay(2);
}
