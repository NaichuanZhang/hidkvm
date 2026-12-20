// Key tables: names, modifiers, combos and US-layout ASCII -> HID usage.
// Pure C++ (no Arduino), unit-tested on the host in test/.
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace hk {

// HID keyboard modifier bits (byte 0 of a boot keyboard report).
enum : uint8_t {
  MOD_LCTRL = 0x01, MOD_LSHIFT = 0x02, MOD_LALT = 0x04, MOD_LGUI = 0x08,
  MOD_RCTRL = 0x10, MOD_RSHIFT = 0x20, MOD_RALT = 0x40, MOD_RGUI = 0x80,
};

const uint8_t KEY_ENTER = 0x28;
const uint8_t KEY_TAB = 0x2B;
const size_t MAX_COMBO_KEYS = 6;

struct Combo {
  uint8_t mods = 0;
  uint8_t keys[MAX_COMBO_KEYS] = {0};
  uint8_t nkeys = 0;
};

// "enter", "f5", "pagedown", "a", "1" ... (case-insensitive). false if unknown.
bool keyByName(const char* name, size_t len, uint8_t& usage);
// "ctrl", "shift", "alt"/"option", "gui"/"cmd"/"super"/"win"/"meta", r-prefixed variants.
bool modByName(const char* name, size_t len, uint8_t& bit);
// US layout. Printable ASCII 0x20..0x7E plus '\n' (Enter) and '\t' (Tab).
bool asciiToKey(char c, uint8_t& usage, bool& shift);
// "ctrl+shift+esc", "cmd+space", "ctrl++", "alt+F4", "!" (= shift+1).
// Letters ignore case (ctrl+A == ctrl+a). Returns false and sets err on failure.
bool parseCombo(const char* s, Combo& out, const char** err);

}  // namespace hk
