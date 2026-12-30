#include "console.h"
#include <Arduino.h>
#include <WiFi.h>
#include "../config.h"
#include "net.h"
#include "state.h"
#include "store.h"
#include "ble_hid.h"
#include "usb_hid.h"

// Line commands on the USB serial port. Secrets are never echoed back.
//   help | status | wifi-ssid <name> | wifi-psk <password> | token <token> | auth on|off
//   screen <w> <h> | output usb|ble|both | ble pair [seconds] | ble disconnect [hold_s] | ble forget
//   cmd <json> | pause | resume | reboot | flashmode | forget

namespace {

String line;

void ok(const char* msg) { Serial.printf("ok %s\n", msg); }
void bad(const char* msg) { Serial.printf("error %s\n", msg); }

void printStatus() {
  Serial.printf("hidkvm %s up %lus\n", FW_VERSION, (unsigned long)(millis() / 1000));
  Serial.printf("wifi ssid=%s up=%d ip=%s rssi=%d ap=%d psk=%s\n", gSettings.ssid.c_str(), (int)g.wifiUp, g.ip,
                (int)g.rssi, (int)g.apMode, gSettings.psk.length() ? "set" : "unset");
  Serial.printf("auth=%s token=%s screen=%ldx%ld paused=%d\n", gSettings.open ? "off" : "token",
                g.tokenSet ? "set" : "unset", long(g.screen.w),
                long(g.screen.h), (int)g.paused);
  Serial.printf("usb mounted=%d suspended=%d protocol=%s leds=%u kb=%lu mouse=%lu errors=%lu\n", (int)g.usbMounted,
                (int)g.usbSuspended, g.hidProtocol ? "report" : "boot", g.leds, (unsigned long)g.kbReports,
                (unsigned long)g.mouseReports, (unsigned long)g.usbErrors);
  Serial.printf("output=%s ble on=%d connected=%d secure=%d peer=%s bonds=%u reports=%lu errors=%lu rejected=%lu\n",
                hk::outputName(gSettings.output), (int)g.bleOn, (int)g.bleConnected, (int)g.bleSecure, g.blePeer,
                (unsigned)g.bleBonds, (unsigned long)g.bleReports, (unsigned long)g.bleErrors,
                (unsigned long)g.bleRejected);
  Serial.printf("display=%d touch=%d heap=%lu psram=%lu error=%s\n", (int)g.displayOk, (int)g.touchOk,
                (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getFreePsram(), g.lastError);
}

void handle(String s) {
  s.trim();
  if (!s.length()) return;
  int sp = s.indexOf(' ');
  String cmd = sp < 0 ? s : s.substring(0, sp);
  String arg = sp < 0 ? String() : s.substring(sp + 1);

  if (cmd == "help") {
    Serial.println("commands: status | wifi-ssid <name> | wifi-psk <password> | token <token> | screen <w> <h> |");
    Serial.println("          output usb|ble|both | ble pair [seconds] | ble disconnect [hold_s] | ble forget |");
    Serial.println("          cmd <json> | pause | resume | reboot | flashmode | forget");
  } else if (cmd == "status") {
    printStatus();
  } else if (cmd == "wifi-ssid") {
    if (!arg.length() || arg.length() > 32) return bad("ssid must be 1..32 chars");
    storeSaveWifi(arg, gSettings.psk);
    gSettings.ssid = arg;
    ok("ssid saved; reboot to apply");
  } else if (cmd == "wifi-psk") {
    if (arg.length() && (arg.length() < 8 || arg.length() > 63)) return bad("password must be 8..63 chars (or empty for open)");
    storeSaveWifi(gSettings.ssid, arg);
    gSettings.psk = arg;
    ok("password saved; reboot to apply");
  } else if (cmd == "token") {
    if (arg.length() < 16 || arg.length() > 128) return bad("token must be 16..128 chars");
    storeSaveToken(arg);
    gSettings.token = arg;
    g.tokenSet = true;
    ok("token saved");
  } else if (cmd == "auth") {
    // off: no token on the LAN API. Only for a trusted LAN/tailnet; the browser guard
    // (no Origin header, Host must be an IP or the board's name) still applies.
    if (arg != "on" && arg != "off") return bad("usage: auth on|off");
    gSettings.open = arg == "off";
    storeSaveOpen(gSettings.open);
    ok(gSettings.open ? "auth off: API open to the LAN" : "auth on: token required");
  } else if (cmd == "screen") {
    long w = 0, h = 0;
    if (sscanf(arg.c_str(), "%ld %ld", &w, &h) != 2 || w < 64 || h < 64 || w > 16384 || h > 16384) return bad("usage: screen <w> <h>");
    storeSaveScreen(w, h);
    gSettings.screenW = w;
    gSettings.screenH = h;
    netApplyScreen();
    ok("screen saved");
  } else if (cmd == "output") {
    uint8_t o;
    if (!hk::parseOutput(arg.c_str(), o)) return bad("usage: output usb|ble|both");
    gSettings.output = o;
    storeSaveOutput(o);
    bleInit();
    netApplyScreen();
    ok(hk::outputName(o));
  } else if (cmd == "ble") {
    if (!g.bleOn) return bad("bluetooth is off: output ble or both first");
    if (arg == "forget") { bleForgetAll(); return ok("bonds deleted"); }
    if (arg.startsWith("disconnect")) {
      String n = arg.substring(10);
      n.trim();
      long hold = n.length() ? n.toInt() : 300;
      if (hold < 0 || hold > 3600) return bad("hold_s must be 0..3600");
      bleDisconnect(hold * 1000UL);
      return ok(hold ? "disconnected, host held off" : "disconnected");
    }
    long sec = 120;
    if (arg.startsWith("pair")) {
      String n = arg.substring(4);
      n.trim();
      if (n.length()) sec = n.toInt();
      if (sec < 10 || sec > 600) return bad("seconds must be 10..600");
      bleOpenPairing(sec * 1000UL);
      return ok("pairing open");
    }
    bad("usage: ble pair [seconds] | ble disconnect [hold_s] | ble forget");
  } else if (cmd == "cmd") {
    String reply;
    int code = runCommand(arg.c_str(), arg.length(), "serial", reply);
    Serial.printf("%d %s\n", code, reply.c_str());
  } else if (cmd == "pause" || cmd == "resume") {
    g.paused = cmd == "pause";
    if (g.paused) g.releaseReq = true;
    logAction("serial", cmd.c_str(), true, 0);
    ok(cmd.c_str());
  } else if (cmd == "reboot") {
    ok("rebooting");
    Serial.flush();
    delay(100);
    ESP.restart();
  } else if (cmd == "flashmode") {
    ok("rebooting into the USB bootloader");
    Serial.flush();
    rebootToBootloader();
  } else if (cmd == "forget") {
    storeErase();
    ok("settings erased; rebooting");
    Serial.flush();
    delay(100);
    ESP.restart();
  } else {
    bad("unknown command (try help)");
  }
}

}  // namespace

void consoleLoop() {
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c == '\n') { handle(line); line = ""; continue; }
    if (line.length() < 4200) line += c;
  }
}
