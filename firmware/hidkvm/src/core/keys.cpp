#include "keys.h"
#include <string.h>

namespace hk {

namespace {

struct Named { const char* name; uint8_t usage; };

const Named NAMED_KEYS[] = {
  {"enter", 0x28}, {"return", 0x28}, {"esc", 0x29}, {"escape", 0x29},
  {"backspace", 0x2A}, {"tab", 0x2B}, {"space", 0x2C}, {"minus", 0x2D},
  {"equal", 0x2E}, {"equals", 0x2E}, {"leftbracket", 0x2F},
  {"rightbracket", 0x30}, {"backslash", 0x31}, {"semicolon", 0x33},
  {"quote", 0x34}, {"grave", 0x35}, {"backtick", 0x35}, {"comma", 0x36},
  {"period", 0x37}, {"dot", 0x37}, {"slash", 0x38}, {"capslock", 0x39},
  {"printscreen", 0x46}, {"prtsc", 0x46}, {"scrolllock", 0x47},
  {"pause", 0x48}, {"insert", 0x49}, {"ins", 0x49}, {"home", 0x4A},
  {"pageup", 0x4B}, {"pgup", 0x4B}, {"delete", 0x4C}, {"del", 0x4C},
  {"end", 0x4D}, {"pagedown", 0x4E}, {"pgdn", 0x4E}, {"right", 0x4F},
  {"left", 0x50}, {"down", 0x51}, {"up", 0x52}, {"numlock", 0x53},
  {"kpslash", 0x54}, {"kpasterisk", 0x55}, {"kpminus", 0x56},
  {"kpplus", 0x57}, {"kpenter", 0x58}, {"kpdot", 0x63}, {"menu", 0x65},
  {"application", 0x65}, {"mute", 0x7F}, {"volumeup", 0x80},
  {"volumedown", 0x81},
};

struct Mod { const char* name; uint8_t bit; };

const Mod MODS[] = {
  {"ctrl", MOD_LCTRL}, {"control", MOD_LCTRL}, {"lctrl", MOD_LCTRL},
  {"shift", MOD_LSHIFT}, {"lshift", MOD_LSHIFT},
  {"alt", MOD_LALT}, {"option", MOD_LALT}, {"opt", MOD_LALT}, {"lalt", MOD_LALT},
  {"gui", MOD_LGUI}, {"cmd", MOD_LGUI}, {"command", MOD_LGUI}, {"super", MOD_LGUI},
  {"win", MOD_LGUI}, {"meta", MOD_LGUI}, {"lgui", MOD_LGUI},
  {"rctrl", MOD_RCTRL}, {"rshift", MOD_RSHIFT}, {"ralt", MOD_RALT},
  {"altgr", MOD_RALT}, {"rgui", MOD_RGUI}, {"rcmd", MOD_RGUI},
};

char lower(char c) { return (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : c; }

bool eqi(const char* a, size_t alen, const char* b) {
  size_t blen = strlen(b);
  if (alen != blen) return false;
  for (size_t i = 0; i < alen; i++) if (lower(a[i]) != b[i]) return false;
  return true;
}

// Unshifted and shifted characters on the US number row and punctuation keys.
struct Sym { char plain; char shifted; uint8_t usage; };
const Sym SYMS[] = {
  {'1', '!', 0x1E}, {'2', '@', 0x1F}, {'3', '#', 0x20}, {'4', '$', 0x21},
  {'5', '%', 0x22}, {'6', '^', 0x23}, {'7', '&', 0x24}, {'8', '*', 0x25},
  {'9', '(', 0x26}, {'0', ')', 0x27}, {'-', '_', 0x2D}, {'=', '+', 0x2E},
  {'[', '{', 0x2F}, {']', '}', 0x30}, {'\\', '|', 0x31}, {';', ':', 0x33},
  {'\'', '"', 0x34}, {'`', '~', 0x35}, {',', '<', 0x36}, {'.', '>', 0x37},
  {'/', '?', 0x38},
};

}  // namespace

bool asciiToKey(char c, uint8_t& usage, bool& shift) {
  shift = false;
  if (c >= 'a' && c <= 'z') { usage = uint8_t(0x04 + (c - 'a')); return true; }
  if (c >= 'A' && c <= 'Z') { usage = uint8_t(0x04 + (c - 'A')); shift = true; return true; }
  if (c == ' ') { usage = 0x2C; return true; }
  if (c == '\n') { usage = KEY_ENTER; return true; }
  if (c == '\t') { usage = KEY_TAB; return true; }
  for (const Sym& s : SYMS) {
    if (c == s.plain) { usage = s.usage; return true; }
    if (c == s.shifted) { usage = s.usage; shift = true; return true; }
  }
  return false;
}

bool keyByName(const char* name, size_t len, uint8_t& usage) {
  if (len == 0) return false;
  if (len == 1) {
    char c = lower(name[0]);
    bool shift;
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) return asciiToKey(c, usage, shift);
  }
  // f1..f24
  if ((name[0] == 'f' || name[0] == 'F') && len >= 2 && len <= 3) {
    int n = 0;
    for (size_t i = 1; i < len; i++) {
      if (name[i] < '0' || name[i] > '9') { n = -1; break; }
      n = n * 10 + (name[i] - '0');
    }
    if (n >= 1 && n <= 12) { usage = uint8_t(0x3A + n - 1); return true; }
    if (n >= 13 && n <= 24) { usage = uint8_t(0x68 + n - 13); return true; }
  }
  // kp0..kp9
  if (len == 3 && eqi(name, 2, "kp") && name[2] >= '0' && name[2] <= '9') {
    usage = name[2] == '0' ? 0x62 : uint8_t(0x59 + (name[2] - '1'));
    return true;
  }
  for (const Named& k : NAMED_KEYS) {
    if (eqi(name, len, k.name)) { usage = k.usage; return true; }
  }
  return false;
}

bool modByName(const char* name, size_t len, uint8_t& bit) {
  for (const Mod& m : MODS) {
    if (eqi(name, len, m.name)) { bit = m.bit; return true; }
  }
  return false;
}

bool parseCombo(const char* s, Combo& out, const char** err) {
  out = Combo();
  const char* e = "";
  if (!s || !*s) { if (err) *err = "empty combo"; return false; }
  const char* p = s;
  bool any = false;
  while (*p) {
    // A token runs to the next '+'. A '+' at the start of a token is the key itself ("ctrl++").
    const char* start = p;
    if (*p == '+') p++;
    while (*p && *p != '+') p++;
    const char* end = p;
    while (start < end && *start == ' ') start++;
    while (end > start && end[-1] == ' ') end--;
    size_t len = size_t(end - start);
    if (*p == '+') {
      p++;
      if (!*p) { e = "combo ends with '+'"; goto fail; }
    }
    if (len == 0) { e = "empty key in combo"; goto fail; }

    uint8_t bit, usage;
    if (modByName(start, len, bit)) { out.mods |= bit; any = true; continue; }
    bool shift = false;
    if (keyByName(start, len, usage)) {
      // fallthrough to add
    } else if (len == 1 && asciiToKey(start[0], usage, shift) && start[0] != ' ') {
      if (shift && !(start[0] >= 'A' && start[0] <= 'Z')) out.mods |= MOD_LSHIFT;
    } else {
      e = "unknown key in combo";
      goto fail;
    }
    bool dup = false;
    for (uint8_t i = 0; i < out.nkeys; i++) if (out.keys[i] == usage) dup = true;
    if (!dup) {
      if (out.nkeys >= MAX_COMBO_KEYS) { e = "more than 6 keys in combo"; goto fail; }
      out.keys[out.nkeys++] = usage;
    }
    any = true;
  }
  if (!any) { e = "empty combo"; goto fail; }
  return true;
fail:
  if (err) *err = e;
  out = Combo();
  return false;
}

}  // namespace hk
