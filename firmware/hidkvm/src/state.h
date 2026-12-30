// Shared device state, read by the UI and the API, written by the USB/net code.
#pragma once
#include <Arduino.h>
#include "core/actions.h"
#include "core/util.h"

struct Status {
  // USB
  volatile bool usbMounted = false;
  volatile bool usbSuspended = false;
  volatile uint8_t hidProtocol = 1;  // 0 = boot (BIOS), 1 = report (OS)
  volatile uint8_t leds = 0;         // bit0 num, bit1 caps, bit2 scroll
  volatile uint32_t kbReports = 0, mouseReports = 0, droppedBoot = 0, usbErrors = 0;
  // Bluetooth LE HID
  volatile bool bleOn = false;         // stack started (output is ble or both)
  volatile bool bleConnected = false;  // a central is connected
  volatile bool bleSecure = false;     // ...and the link is encrypted with a bond we accept
  char blePeer[18] = "-";
  volatile uint8_t bleBonds = 0;
  volatile uint32_t blePairUntilMs = 0;  // pairing window end (0 = closed)
  volatile uint32_t bleReports = 0, bleErrors = 0, bleRejected = 0, bleDrops = 0;
  volatile uint8_t bleLastReason = 0;  // HCI reason of the last disconnect
  char bleHeld[18] = "-";                 // host dropped by bleDisconnect() and kept out
  volatile uint32_t bleHoldUntilMs = 0;   // hold end (0 = no hold)
  volatile uint32_t bleHeldDrops = 0;     // connections from the held host refused
  // Network
  char ssid[33] = {0};
  char ip[16] = "0.0.0.0";
  char mac[18] = {0};
  volatile int rssi = 0;
  volatile bool wifiUp = false;
  volatile bool apMode = false;
  char apSsid[24] = {0};
  char apPass[16] = {0};
  volatile uint32_t requests = 0, authFails = 0, rateLimited = 0;
  char lastClient[16] = "-";
  volatile uint32_t lastReqAtMs = 0, lastDurMs = 0;
  // Control
  volatile bool paused = false;
  volatile bool busy = false;
  volatile bool releaseReq = false;  // UI asks the API loop to release held keys/buttons
  char busyWhat[64] = {0};
  volatile uint32_t lastActivityMs = 0;
  // Pointer
  volatile bool hasAbs = false;
  volatile uint16_t absX = 0, absY = 0;
  hk::Screen screen;
  // Target view: the latest screenshot of the target computer, pushed by the agent
  volatile uint16_t viewW = 0, viewH = 0;
  volatile uint32_t viewAtMs = 0, viewCount = 0;
  // System
  int resetReason = 0;
  bool tokenSet = false;
  bool displayOk = false, touchOk = false;
  volatile bool uiFrozen = false;  // set while /api/screen.bmp streams the framebuffer
  char lastError[64] = {0};
};

extern Status g;
extern hk::Ring<16> gLog;
extern SemaphoreHandle_t gLock;

void logAction(const char* source, const char* what, bool ok, uint32_t durMs);
void setError(const char* msg);
