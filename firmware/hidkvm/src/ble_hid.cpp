#include "ble_hid.h"
#include <Arduino.h>
#include <BLE.h>
#include <hid/HIDTypes.h>
#include <host/ble_gap.h>
#include <vector>
#include "config.h"
#include "state.h"
#include "store.h"

// From the core's BLE library (BLE.nimble.cpp): where a connection's events go by default.
int nimbleForwardServerGapEvent(struct ble_gap_event* event);

namespace {

const uint8_t RID_KB = 1, RID_REL = 2, RID_ABS = 3, RID_CONSUMER = 4;

// Hosts (iPadOS above all) cache this map per bond: changing it means "Forget This
// Device" and pairing again. So the consumer collection is declared now, before it is used.
// clang-format off
const uint8_t REPORT_MAP[] = {
  // Keyboard, report 1: modifiers, reserved, 6 keys
  USAGE_PAGE(1), 0x01, USAGE(1), 0x06, COLLECTION(1), 0x01,
    REPORT_ID(1), RID_KB,
    USAGE_PAGE(1), 0x07, USAGE_MINIMUM(1), 0xE0, USAGE_MAXIMUM(1), 0xE7,
    LOGICAL_MINIMUM(1), 0x00, LOGICAL_MAXIMUM(1), 0x01,
    REPORT_SIZE(1), 0x01, REPORT_COUNT(1), 0x08, HIDINPUT(1), 0x02,
    REPORT_COUNT(1), 0x01, REPORT_SIZE(1), 0x08, HIDINPUT(1), 0x01,
    // LEDs (host -> board): num, caps, scroll, compose, kana + 3 bits padding
    REPORT_COUNT(1), 0x05, REPORT_SIZE(1), 0x01,
    USAGE_PAGE(1), 0x08, USAGE_MINIMUM(1), 0x01, USAGE_MAXIMUM(1), 0x05,
    HIDOUTPUT(1), 0x02,
    REPORT_COUNT(1), 0x01, REPORT_SIZE(1), 0x03, HIDOUTPUT(1), 0x01,
    REPORT_COUNT(1), 0x06, REPORT_SIZE(1), 0x08,
    LOGICAL_MINIMUM(1), 0x00, LOGICAL_MAXIMUM(1), 0xE7,
    USAGE_PAGE(1), 0x07, USAGE_MINIMUM(1), 0x00, USAGE_MAXIMUM(1), 0xE7,
    HIDINPUT(1), 0x00,
  END_COLLECTION(0),

  // Relative mouse, report 2: 5 buttons, x, y, wheel. Buttons live only here (see
  // HidSink::mouseAbs), exactly like the USB side.
  USAGE_PAGE(1), 0x01, USAGE(1), 0x02, COLLECTION(1), 0x01,
    REPORT_ID(1), RID_REL,
    USAGE(1), 0x01, COLLECTION(1), 0x00,
      USAGE_PAGE(1), 0x09, USAGE_MINIMUM(1), 0x01, USAGE_MAXIMUM(1), 0x05,
      LOGICAL_MINIMUM(1), 0x00, LOGICAL_MAXIMUM(1), 0x01,
      REPORT_SIZE(1), 0x01, REPORT_COUNT(1), 0x05, HIDINPUT(1), 0x02,
      REPORT_SIZE(1), 0x03, REPORT_COUNT(1), 0x01, HIDINPUT(1), 0x01,
      USAGE_PAGE(1), 0x01, USAGE(1), 0x30, USAGE(1), 0x31, USAGE(1), 0x38,
      LOGICAL_MINIMUM(1), 0x81, LOGICAL_MAXIMUM(1), 0x7F,
      REPORT_SIZE(1), 0x08, REPORT_COUNT(1), 0x03, HIDINPUT(1), 0x06,
    END_COLLECTION(0),
  END_COLLECTION(0),

  // Absolute pointer, report 3: x, y in 0..32767, position only
  USAGE_PAGE(1), 0x01, USAGE(1), 0x02, COLLECTION(1), 0x01,
    REPORT_ID(1), RID_ABS,
    USAGE(1), 0x01, COLLECTION(1), 0x00,
      USAGE_PAGE(1), 0x01, USAGE(1), 0x30, USAGE(1), 0x31,
      LOGICAL_MINIMUM(1), 0x00, LOGICAL_MAXIMUM(2), 0xFF, 0x7F,
      REPORT_SIZE(1), 0x10, REPORT_COUNT(1), 0x02, HIDINPUT(1), 0x02,
    END_COLLECTION(0),
  END_COLLECTION(0),

  // Consumer control, report 4: one 16-bit usage (Home 0x223, volume, brightness...)
  USAGE_PAGE(1), 0x0C, USAGE(1), 0x01, COLLECTION(1), 0x01,
    REPORT_ID(1), RID_CONSUMER,
    LOGICAL_MINIMUM(1), 0x00, LOGICAL_MAXIMUM(2), 0xFF, 0x03,
    USAGE_MINIMUM(1), 0x00, USAGE_MAXIMUM(2), 0xFF, 0x03,
    REPORT_SIZE(1), 0x10, REPORT_COUNT(1), 0x01, HIDINPUT(1), 0x00,
  END_COLLECTION(0),
};
// clang-format on

struct __attribute__((packed)) KbReport { uint8_t mods, reserved, keys[6]; };
struct __attribute__((packed)) RelReport { uint8_t buttons; int8_t x, y, wheel; };
struct __attribute__((packed)) AbsReport { uint16_t x, y; };

BLEServer server;
BLECharacteristic inKb, inRel, inAbs, inConsumer, outLeds;
std::vector<BTAddress> known;  // bonds we accepted; anything else is dropped

volatile uint16_t connHandle = 0xFFFF;
volatile uint32_t connectedAtMs = 0;
volatile bool dropPending = false;
volatile bool refusedRepeat = false;
volatile bool rejectPending = false;  // delete rejectAddr's bond, then drop the link
BTAddress rejectAddr;
volatile bool securePending = false;  // ask the host to encrypt (HID needs it; macOS waits for us)
// Per connection: did this link run a fresh pairing (new keys), and was it let in by
// the pairing window? A known address alone is not enough: an address can be copied,
// and a copy that re-pairs from scratch must not inherit the real host's trust.
volatile bool freshPair = false, viaWindow = false;
volatile bool bondedAtConnect = false;  // we held a bond for this peer when it connected
volatile bool kbHeld = false, btnHeld = false, releaseStale = false;
bool advertising = false;
BTAddress connOta, peerId;  // the current link's over-the-air and identity addresses
// The host bleDisconnect() keeps out. A bonded host can come back under a new private
// address, so it is matched by its identity too (known only once the link is secure).
BTAddress heldOta, heldId;
bool heldHasId = false;

bool isKnown(const BTAddress& a) {
  for (auto& k : known)
    if (k == a) return true;
  return false;
}

bool hasBond(const BTAddress& a) {
  for (auto& b : BLE.getSecurity().getBondedDevices())
    if (b == a) return true;
  return false;
}

void refreshBonds() {
  g.bleBonds = (uint8_t)BLE.getSecurity().getBondedDevices().size();
}

bool pairingOpen() { return g.blePairUntilMs && (int32_t)(g.blePairUntilMs - millis()) > 0; }
bool holdActive() { return g.bleHoldUntilMs && (int32_t)(g.bleHoldUntilMs - millis()) > 0; }
bool isHeld(const BTAddress& a) { return holdActive() && (a == heldOta || (heldHasId && a == heldId)); }

void updateAdvertising() {
  // Advertise only when someone may connect: a bonded host coming back, or a new one
  // during the pairing window. With no bonds and the window closed the radio stays quiet.
  // A held host does not count: advertising only for it would invite a reconnect storm.
  int others = (int)g.bleBonds - (holdActive() && heldHasId ? 1 : 0);
  bool want = g.bleOn && !g.bleConnected && (others > 0 || pairingOpen());
  if (want == advertising) return;
  if (want) BLE.startAdvertising(); else BLE.stopAdvertising();
  advertising = want;
}

// A bonded peer asks to pair again. The library answers this by deleting the bond on the
// host task, whose 4 KB stack that nearly fills (an interrupt on top overflowed it), and it
// does so for anyone who copies a bonded address. So take the event before the library:
// window closed: refuse and keep the bond, so a copy cannot wipe the real host's keys.
// window open: delete the old bond on a task with room for it, then let the pairing go on.
struct { ble_addr_t peer; SemaphoreHandle_t done; } wipe;

void wipeTask(void*) {
  ble_store_util_delete_peer(&wipe.peer);
  xSemaphoreGive(wipe.done);
  vTaskDelete(nullptr);
}

int onRepeatPairing(uint16_t handle) {
  ble_gap_conn_desc d;
  if (handle != connHandle || ble_gap_conn_find(handle, &d) != 0) return BLE_GAP_REPEAT_PAIRING_IGNORE;
  if (!pairingOpen() && !viaWindow) {
    if (!g.bleSecure) {
      g.bleRejected++;
      refusedRepeat = dropPending = true;  // logged in blePoll: printf is too big for this stack
    }
    return BLE_GAP_REPEAT_PAIRING_IGNORE;
  }
  if (!wipe.done) wipe.done = xSemaphoreCreateBinary();
  if (!wipe.done) return BLE_GAP_REPEAT_PAIRING_IGNORE;
  wipe.peer = d.peer_id_addr;
  if (xTaskCreate(wipeTask, "ble_wipe", 6144, nullptr, uxTaskPriorityGet(nullptr), nullptr) != pdPASS)
    return BLE_GAP_REPEAT_PAIRING_IGNORE;
  xSemaphoreTake(wipe.done, portMAX_DELAY);
  freshPair = true;
  return BLE_GAP_REPEAT_PAIRING_RETRY;
}

int onConnGapEvent(ble_gap_event* e, void*) {
  if (e->type == BLE_GAP_EVENT_REPEAT_PAIRING) return onRepeatPairing(e->repeat_pairing.conn_handle);
  return nimbleForwardServerGapEvent(e);
}

bool send(BLECharacteristic& c, const void* data, size_t len) {
  if (!bleReady()) { if (g.bleConnected) g.bleErrors++; return false; }
  BTStatus st = c.notify(connHandle, (const uint8_t*)data, len);
  if (!st) { g.bleErrors++; return false; }
  g.bleReports++;
  g.lastActivityMs = millis();
  return true;
}

}  // namespace

bool bleReady() { return g.bleOn && g.bleConnected && g.bleSecure && connHandle != 0xFFFF; }

void bleInit() {
  if (g.bleOn || gSettings.output == hk::OUT_USB) return;
  BTStatus st = BLE.begin(BLE_NAME);
  if (!st) {
    setError("bluetooth init failed");
    Serial.printf("[ble] init failed: %s\n", st.toString());
    return;
  }
  BLESecurity sec = BLE.getSecurity();
  // Just Works: the board has no keypad to enter a passkey. The pairing window (and
  // dropping bonds made outside it) is what keeps strangers out.
  sec.setIOCapability(BLEIOCapability::NoInputNoOutput);
  sec.setAuthenticationMode(true, false, true);  // bond, no MITM, LE Secure Connections
  sec.onAuthenticationComplete([](const BLEConnInfo& c, bool ok) {
    Serial.printf("[ble] auth %s peer=%s bonded=%d enc=%d\n", ok ? "ok" : "failed",
                  c.getIdAddress().toString().c_str(), (int)c.isBonded(), (int)c.isEncrypted());
    if (!ok) {
      // macOS sometimes re-runs security on a link that is already encrypted with our
      // bond, and that second round can "fail" while the link stays fine. Only a link
      // that never got secure is dropped.
      if (!g.bleSecure) dropPending = true;
      return;
    }
    BTAddress id = c.getIdAddress();
    if (isHeld(id)) {  // the held host under a new address: drop it, keep its bond
      g.bleHeldDrops++;
      dropPending = true;
      return;
    }
    if (pairingOpen() || viaWindow) {
      if (!isKnown(id)) known.push_back(id);
      viaWindow = true;
      g.bleSecure = true;
      peerId = id;
      hk::copyStr(g.blePeer, sizeof g.blePeer, id.toString().c_str());
      g.blePairUntilMs = 0;  // one new host per window
    } else if (isKnown(id) && !freshPair) {  // a bonded host restoring its keys
      g.bleSecure = true;
      peerId = id;
      hk::copyStr(g.blePeer, sizeof g.blePeer, id.toString().c_str());
    } else {
      // Not here: deleting a bond from inside the stack's own callback panics the board.
      rejectAddr = id;
      rejectPending = true;
    }
  });

  // Fresh pairings are only visible as GAP events; the lib reports them as one
  // "authentication complete" either way. The listener can arrive before or after it.
  // PARING_COMPLETE alone proves nothing: the stack also sends it when a bonded host just
  // restores its keys (Windows does so on every reconnect). New keys mean either a repeat
  // pairing (see onRepeatPairing; listeners do not get that event) or a peer that had no
  // bond when it connected, whatever identity it claims while pairing.
  BLE.setCustomGapHandler([](void* ev, void*) -> int {
    auto* e = static_cast<ble_gap_event*>(ev);
    if (e->type == BLE_GAP_EVENT_PARING_COMPLETE && e->pairing_complete.conn_handle == connHandle &&
               e->pairing_complete.status == 0) {
      if (bondedAtConnect && !freshPair) {
        Serial.println("[ble] keys restored");
        return 0;
      }
      freshPair = true;
      Serial.printf("[ble] pairing complete (window %s)\n", pairingOpen() || viaWindow ? "open" : "closed");
      if (g.bleSecure && !viaWindow) {  // accepted as a known host a moment ago: revoke
        g.bleSecure = false;
        rejectAddr = BTAddress(g.blePeer);
        rejectPending = true;
      }
    }
    return 0;
  });

  server = BLE.createServer();
  server.advertiseOnDisconnect(false);
  server.onConnect([](BLEServer& s, const BLEConnInfo& c) {
    Serial.printf("[ble] connect %s\n", c.getAddress().toString().c_str());
    if (g.bleConnected) { s.disconnect(c.getHandle()); return; }  // one host at a time
    if (isHeld(c.getAddress()) || isHeld(c.getIdAddress())) {    // kept out by bleDisconnect()
      s.disconnect(c.getHandle());
      g.bleHeldDrops++;
      advertising = false;  // the stack stopped advertising on connect; blePoll restarts it
      return;
    }
    connHandle = c.getHandle();
    connOta = c.getAddress();
    connectedAtMs = millis();
    g.bleConnected = true;
    g.bleSecure = false;
    freshPair = viaWindow = false;
    bondedAtConnect = hasBond(c.getIdAddress());
    ble_gap_set_event_cb(connHandle, onConnGapEvent, nullptr);
    securePending = true;
    advertising = false;  // the stack stops advertising on connect
  });
  server.onDisconnect([](BLEServer&, const BLEConnInfo& c, uint8_t reason) {
    if (c.getHandle() != connHandle) return;
    Serial.printf("[ble] disconnect reason 0x%02x\n", reason);
    g.bleDrops++;
    g.bleLastReason = reason;
    connHandle = 0xFFFF;
    g.bleConnected = false;
    g.bleSecure = false;
    hk::copyStr(g.blePeer, sizeof g.blePeer, "-");
  });

  BLEHIDDevice hid(server);
  hid.manufacturer("hidkvm");
  hid.pnp(0x02, 0x303A, 0x4001, 0x0100);  // USB-IF vendor id source, Espressif VID
  hid.hidInfo(0x00, 0x02);                // normally connectable
  hid.reportMap(REPORT_MAP, sizeof(REPORT_MAP));
  hid.setBatteryLevel(100);
  inKb = hid.inputReport(RID_KB);
  inRel = hid.inputReport(RID_REL);
  inAbs = hid.inputReport(RID_ABS);
  inConsumer = hid.inputReport(RID_CONSUMER);
  outLeds = hid.outputReport(RID_KB);
  outLeds.onWrite([](BLECharacteristic& c, const BLEConnInfo&) {
    size_t n = 0;
    const uint8_t* v = c.getValue(&n);
    if (n >= 1 && gSettings.output != hk::OUT_USB) g.leds = v[0];
  });
  server.start();

  BLEAdvertising adv = BLE.getAdvertising();
  adv.setAppearance(0x03C0);  // HID generic
  adv.addServiceUUID(BLEUUID((uint16_t)0x1812));
  adv.setScanResponse(true);

  for (auto& a : BLE.getSecurity().getBondedDevices()) known.push_back(a);
  g.bleOn = true;
  refreshBonds();
  updateAdvertising();
  Serial.printf("[ble] up as %s, %u bond(s)\n", BLE_NAME, (unsigned)g.bleBonds);
}

void blePoll() {
  if (!g.bleOn) return;
  // A connection that never authenticates would hold the only slot; drop it.
  if (g.bleConnected && !g.bleSecure && millis() - connectedAtMs > 15000) dropPending = true;
  if (securePending && g.bleConnected && millis() - connectedAtMs > 300) {
    securePending = false;
    BTStatus st = BLE.getSecurity().startSecurity(connHandle);
    if (!st) Serial.printf("[ble] startSecurity: %s\n", st.toString());
  }
  if (rejectPending) {
    rejectPending = false;
    g.bleSecure = false;
    if (connHandle != 0xFFFF) server.disconnect(connHandle);  // drop first, then forget
    delay(50);
    BTStatus st = BLE.getSecurity().deleteBond(rejectAddr);
    for (size_t i = 0; i < known.size(); i++)
      if (known[i] == rejectAddr) { known.erase(known.begin() + i); break; }
    g.bleRejected++;
    Serial.printf("[ble] rejected %s (pairing window closed), bond delete: %s\n",
                  rejectAddr.toString().c_str(), st.toString());
    refreshBonds();
  }
  if (dropPending) {
    dropPending = false;
    if (refusedRepeat) Serial.println("[ble] refused: a known address asked for new keys, pairing window closed");
    refusedRepeat = false;
    if (connHandle != 0xFFFF) server.disconnect(connHandle);
  }
  if (g.blePairUntilMs && !pairingOpen()) g.blePairUntilMs = 0;
  if (g.bleHoldUntilMs && !holdActive()) {
    g.bleHoldUntilMs = 0;
    hk::copyStr(g.bleHeld, sizeof g.bleHeld, "-");
  }
  if (releaseStale && bleReady()) {
    bool ok = true;
    if (kbHeld) { KbReport r = {}; if (send(inKb, &r, sizeof r)) kbHeld = false; else ok = false; }
    if (btnHeld) { RelReport r = {}; if (send(inRel, &r, sizeof r)) btnHeld = false; else ok = false; }
    if (ok) releaseStale = false;
  }
  static uint32_t lastBondCheck = 0;
  if (millis() - lastBondCheck > 2000) { lastBondCheck = millis(); refreshBonds(); }
  updateAdvertising();
}

void bleOpenPairing(uint32_t ms) {
  if (!g.bleOn) return;
  g.blePairUntilMs = millis() + ms;
  if (!g.blePairUntilMs) g.blePairUntilMs = 1;
  updateAdvertising();
}

void bleDisconnect(uint32_t holdMs) {
  if (!g.bleOn) return;
  g.bleHoldUntilMs = 0;
  hk::copyStr(g.bleHeld, sizeof g.bleHeld, "-");
  if (connHandle == 0xFFFF) return;
  if (holdMs) {
    heldOta = connOta;
    heldHasId = g.bleSecure;  // an unauthenticated link has no identity yet
    if (heldHasId) heldId = peerId;
    hk::copyStr(g.bleHeld, sizeof g.bleHeld, heldHasId ? g.blePeer : connOta.toString().c_str());
    g.bleHoldUntilMs = millis() + holdMs;
    if (!g.bleHoldUntilMs) g.bleHoldUntilMs = 1;
  }
  server.disconnect(connHandle);
}

void bleForgetAll() {
  if (!g.bleOn) return;
  if (connHandle != 0xFFFF) server.disconnect(connHandle);
  BLE.getSecurity().deleteAllBonds();
  known.clear();
  refreshBonds();
}

bool BleSink::keyboard(uint8_t mods, const uint8_t keys[6]) {
  KbReport r;
  r.mods = mods;
  r.reserved = 0;
  memcpy(r.keys, keys, 6);
  bool ok = send(inKb, &r, sizeof r);
  if (ok) {
    kbHeld = mods != 0;
    for (int i = 0; i < 6; i++) kbHeld = kbHeld || keys[i];
  } else releaseStale = true;
  return ok;
}

bool BleSink::mouseAbs(uint16_t x, uint16_t y) {
  AbsReport r = {x, y};
  bool ok = send(inAbs, &r, sizeof r);
  if (ok) { g.hasAbs = true; g.absX = x; g.absY = y; }
  return ok;
}

bool BleSink::mouseRel(uint8_t buttons, int8_t dx, int8_t dy, int8_t wheel) {
  RelReport r = {buttons, dx, dy, wheel};
  bool ok = send(inRel, &r, sizeof r);
  if (ok) { btnHeld = buttons != 0; if (dx || dy) g.hasAbs = false; }
  else releaseStale = true;
  return ok;
}

void BleSink::sleepMs(uint32_t ms) { delay(ms); }

bool BleSink::cancelled() { return g.paused; }
