#include "usb_hid.h"
#include <Arduino.h>
#include "USB.h"
#include "USBHID.h"
#include "USBHIDKeyboard.h"
#include "esp32-hal-tinyusb.h"
#include "class/hid/hid_device.h"
#include "state.h"

// Order matters: the first USBHID constructed decides the interface protocol, and the
// keyboard asks for the boot keyboard protocol so BIOS/UEFI setup screens accept it.
// All objects live in this one file so their construction order is the order below.
static USBHIDKeyboard Keyboard;

namespace {

const uint8_t RID_REL = 8;  // core uses 1..6; keep clear of them
const uint8_t RID_ABS = 9;

const uint8_t REL_DESC[] = {TUD_HID_REPORT_DESC_MOUSE(HID_REPORT_ID(RID_REL))};
// Absolute pointer: X/Y in 0..32767 and nothing else (see HidSink::mouseAbs).
const uint8_t ABS_DESC[] = {
  HID_USAGE_PAGE(HID_USAGE_PAGE_DESKTOP), HID_USAGE(HID_USAGE_DESKTOP_MOUSE),
  HID_COLLECTION(HID_COLLECTION_APPLICATION),
    HID_REPORT_ID(RID_ABS)
    HID_USAGE(HID_USAGE_DESKTOP_POINTER),
    HID_COLLECTION(HID_COLLECTION_PHYSICAL),
      HID_USAGE_PAGE(HID_USAGE_PAGE_DESKTOP),
      HID_USAGE(HID_USAGE_DESKTOP_X), HID_USAGE(HID_USAGE_DESKTOP_Y),
      HID_LOGICAL_MIN(0), HID_LOGICAL_MAX_N(0x7FFF, 2),
      HID_REPORT_SIZE(16), HID_REPORT_COUNT(2),
      HID_INPUT(HID_DATA | HID_VARIABLE | HID_ABSOLUTE),
    HID_COLLECTION_END,
  HID_COLLECTION_END,
};
struct __attribute__((packed)) AbsReport { uint16_t x, y; };

class Pointer : public USBHIDDevice {
 public:
  Pointer(const uint8_t* desc, uint16_t len) : desc_(desc), len_(len) {
    USBHID::addDevice(this, len_);
  }
  uint16_t _onGetDescriptor(uint8_t* buf) override {
    memcpy(buf, desc_, len_);
    return len_;
  }
  USBHID hid;

 private:
  const uint8_t* desc_;
  uint16_t len_;
};

Pointer relPtr(REL_DESC, sizeof(REL_DESC));
Pointer absPtr(ABS_DESC, sizeof(ABS_DESC));

void onUsbEvent(void*, esp_event_base_t base, int32_t id, void*) {
  if (base != ARDUINO_USB_EVENTS) return;
  switch (id) {
    case ARDUINO_USB_STARTED_EVENT: g.usbMounted = true; g.usbSuspended = false; break;
    case ARDUINO_USB_STOPPED_EVENT: g.usbMounted = false; break;
    case ARDUINO_USB_SUSPEND_EVENT: g.usbSuspended = true; break;
    case ARDUINO_USB_RESUME_EVENT: g.usbSuspended = false; break;
  }
}

void onHidEvent(void*, esp_event_base_t base, int32_t id, void* data) {
  if (base == ARDUINO_USB_HID_KEYBOARD_EVENTS && id == ARDUINO_USB_HID_KEYBOARD_LED_EVENT) {
    g.leds = ((arduino_usb_hid_keyboard_event_data_t*)data)->leds;
  } else if (base == ARDUINO_USB_HID_EVENTS && id == ARDUINO_USB_HID_SET_PROTOCOL_EVENT) {
    g.hidProtocol = ((arduino_usb_hid_event_data_t*)data)->set_protocol.protocol;
  }
}

// What the host last received. If a release fails (host asleep, cable glitch) the host
// keeps the old report, i.e. a held key or button; usbPoll() retries the release.
bool kbHeld = false, btnHeld = false, releaseStale = false;

bool ready() {
  return tud_mounted() && !tud_suspended() && relPtr.hid.ready();
}

}  // namespace

void usbInit() {
  USB.onEvent(onUsbEvent);
  Keyboard.onEvent(onHidEvent);
  relPtr.hid.onEvent(ARDUINO_USB_HID_SET_PROTOCOL_EVENT, onHidEvent);
  Keyboard.begin();
  relPtr.hid.begin();
  absPtr.hid.begin();
  // With "USB CDC On Boot" the core has already started USB and Serial before setup().
  g.usbMounted = tud_mounted();
}

void usbPoll() {
  g.usbMounted = tud_mounted();
  g.usbSuspended = tud_suspended();
  g.hidProtocol = tud_hid_n_get_protocol(0);
  if (releaseStale && ready()) {
    bool ok = true;
    if (kbHeld) {
      KeyReport r = {};
      if (relPtr.hid.SendReport(HID_REPORT_ID_KEYBOARD, &r, sizeof(r))) kbHeld = false; else ok = false;
    }
    if (btnHeld && tud_hid_n_get_protocol(0) != HID_PROTOCOL_BOOT) {
      hid_mouse_report_t m = {0, 0, 0, 0, 0};
      if (relPtr.hid.SendReport(RID_REL, &m, sizeof(m))) btnHeld = false; else ok = false;
    }
    if (ok) releaseStale = false;
  }
}

bool UsbSink::keyboard(uint8_t mods, const uint8_t keys[6]) {
  if (!ready()) { g.usbErrors++; releaseStale = true; return false; }
  KeyReport r;
  r.modifiers = mods;
  r.reserved = 0;
  memcpy(r.keys, keys, 6);
  bool ok = relPtr.hid.SendReport(HID_REPORT_ID_KEYBOARD, &r, sizeof(r));
  if (ok) {
    g.kbReports++;
    kbHeld = mods != 0;
    for (int i = 0; i < 6; i++) kbHeld = kbHeld || keys[i];
  } else {
    g.usbErrors++;
    releaseStale = true;
  }
  g.lastActivityMs = millis();
  return ok;
}

bool UsbSink::mouseAbs(uint16_t x, uint16_t y) {
  if (!ready()) { g.usbErrors++; return false; }
  // In boot protocol the host only understands keyboard reports, and the report ID
  // is stripped, so a pointer report would be misread as keys. Drop it instead.
  if (tud_hid_n_get_protocol(0) == HID_PROTOCOL_BOOT) { g.droppedBoot++; return true; }
  AbsReport r = {x, y};
  bool ok = absPtr.hid.SendReport(RID_ABS, &r, sizeof(r));
  if (ok) { g.mouseReports++; g.hasAbs = true; g.absX = x; g.absY = y; } else g.usbErrors++;
  g.lastActivityMs = millis();
  return ok;
}

bool UsbSink::mouseRel(uint8_t buttons, int8_t dx, int8_t dy, int8_t wheel) {
  if (!ready()) { g.usbErrors++; releaseStale = true; return false; }
  if (tud_hid_n_get_protocol(0) == HID_PROTOCOL_BOOT) { g.droppedBoot++; return true; }
  hid_mouse_report_t r = {buttons, dx, dy, wheel, 0};
  bool ok = relPtr.hid.SendReport(RID_REL, &r, sizeof(r));
  if (ok) { g.mouseReports++; btnHeld = buttons != 0; if (dx || dy) g.hasAbs = false; }
  else { g.usbErrors++; releaseStale = true; }
  g.lastActivityMs = millis();
  return ok;
}

void UsbSink::sleepMs(uint32_t ms) { delay(ms); }

bool UsbSink::cancelled() { return g.paused; }

void rebootToBootloader() {
  delay(200);  // let the HTTP reply leave
  usb_persist_restart(RESTART_BOOTLOADER);
}
