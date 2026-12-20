// USB side: boot-protocol keyboard + relative mouse + absolute pointer on one
// HID interface, plus the CDC serial console (Serial) for provisioning/flashing.
#pragma once
#include "core/actions.h"

void usbInit();
// Refresh mounted/suspended/protocol in the shared status.
void usbPoll();

class UsbSink : public hk::HidSink {
 public:
  bool keyboard(uint8_t mods, const uint8_t keys[6]) override;
  bool mouseAbs(uint16_t x, uint16_t y) override;
  bool mouseRel(uint8_t buttons, int8_t dx, int8_t dy, int8_t wheel) override;
  void sleepMs(uint32_t ms) override;
  bool cancelled() override;
};

// Reboot into the ROM serial bootloader so esptool can flash over USB.
void rebootToBootloader();
