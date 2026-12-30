// Bluetooth LE side: the same keyboard + relative mouse + absolute pointer as USB, plus
// consumer keys, as a BLE HID (HOGP) peripheral. Lets the target's USB port stay free.
//
// Pairing is closed by default. bleOpenPairing() opens a window (console `ble pair`,
// POST /api/ble {"pair":true}); a peer that bonds while it is closed is dropped and its
// bond deleted, so nobody nearby can pair and read what the agent types.
#pragma once
#include "core/actions.h"

// Starts the stack when gSettings.output includes Bluetooth. Safe to call again.
void bleInit();
void blePoll();
void bleOpenPairing(uint32_t ms);
void bleForgetAll();
// Drops the connected host and keeps it out for holdMs (0: it may come straight back),
// without touching its bond. The hold replaces any earlier one, so with nothing
// connected this only lifts the hold.
void bleDisconnect(uint32_t holdMs);
bool bleReady();  // connected, encrypted, and the host subscribed

class BleSink : public hk::HidSink {
 public:
  bool keyboard(uint8_t mods, const uint8_t keys[6]) override;
  bool mouseAbs(uint16_t x, uint16_t y) override;
  bool mouseRel(uint8_t buttons, int8_t dx, int8_t dy, int8_t wheel) override;
  void sleepMs(uint32_t ms) override;
  bool cancelled() override;
};
