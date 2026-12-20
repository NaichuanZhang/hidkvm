// keys.h: ASCII -> HID usage (US layout), key/modifier names, combo parsing.
// Expected values come from the USB HID Usage Tables, keyboard page 0x07.
#include "minitest.h"
#include "keys.h"
#include <cstdio>
#include <cstring>
#include <string>
using namespace hk;

namespace {

struct Exp { char c; uint8_t usage; bool shift; };

// Every printable ASCII character that is not a letter or digit, US layout.
const Exp PUNCT[] = {
  {' ', 0x2C, false}, {'!', 0x1E, true},  {'"', 0x34, true},  {'#', 0x20, true},
  {'$', 0x21, true},  {'%', 0x22, true},  {'&', 0x24, true},  {'\'', 0x34, false},
  {'(', 0x26, true},  {')', 0x27, true},  {'*', 0x25, true},  {'+', 0x2E, true},
  {',', 0x36, false}, {'-', 0x2D, false}, {'.', 0x37, false}, {'/', 0x38, false},
  {':', 0x33, true},  {';', 0x33, false}, {'<', 0x36, true},  {'=', 0x2E, false},
  {'>', 0x37, true},  {'?', 0x38, true},  {'@', 0x1F, true},  {'[', 0x2F, false},
  {'\\', 0x31, false},{']', 0x30, false}, {'^', 0x23, true},  {'_', 0x2D, true},
  {'`', 0x35, false}, {'{', 0x2F, true},  {'|', 0x31, true},  {'}', 0x30, true},
  {'~', 0x35, true},
};

bool expected(char c, uint8_t& usage, bool& shift) {
  if (c >= 'a' && c <= 'z') { usage = uint8_t(0x04 + (c - 'a')); shift = false; return true; }
  if (c >= 'A' && c <= 'Z') { usage = uint8_t(0x04 + (c - 'A')); shift = true; return true; }
  const char* digits = "1234567890";  // 0x1E..0x27 in this order
  for (int i = 0; i < 10; i++) if (c == digits[i]) { usage = uint8_t(0x1E + i); shift = false; return true; }
  for (const Exp& e : PUNCT) if (e.c == c) { usage = e.usage; shift = e.shift; return true; }
  return false;
}

bool kbn(const char* s, uint8_t& u) { return keyByName(s, strlen(s), u); }
uint8_t kbnv(const char* s) { uint8_t u = 0xEE; if (!keyByName(s, strlen(s), u)) return 0xFF; return u; }
bool mbn(const char* s, uint8_t& b) { return modByName(s, strlen(s), b); }
uint8_t mbnv(const char* s) { uint8_t b = 0; if (!modByName(s, strlen(s), b)) return 0xFF; return b; }

bool combo(const char* s, Combo& c, std::string& err) {
  const char* e = nullptr;
  bool ok = parseCombo(s, c, &e);
  err = e ? e : "";
  return ok;
}

bool comboIsEmpty(const Combo& c) {
  if (c.mods || c.nkeys) return false;
  for (size_t i = 0; i < MAX_COMBO_KEYS; i++) if (c.keys[i]) return false;
  return true;
}

}  // namespace

// ---------- asciiToKey ----------

TEST(keys_ascii_all_printable) {
  int covered = 0;
  for (int i = 0x20; i <= 0x7E; i++) {
    char c = char(i);
    uint8_t eu = 0; bool es = false;
    CHECK(expected(c, eu, es));  // table itself covers every printable char
    uint8_t u = 0; bool s = !es;
    bool ok = asciiToKey(c, u, s);
    if (!ok || u != eu || s != es)
      std::printf("  char 0x%02x '%c': got ok=%d usage=0x%02x shift=%d, want 0x%02x shift=%d\n",
                  i, c, ok, u, s, eu, es);
    CHECK(ok);
    CHECK_EQ(u, eu);
    CHECK_EQ(s, es);
    covered++;
  }
  CHECK_EQ(covered, 95);
}

TEST(keys_ascii_spot_values) {
  uint8_t u; bool s;
  CHECK(asciiToKey('a', u, s)); CHECK_EQ(u, uint8_t(0x04)); CHECK(!s);
  CHECK(asciiToKey('z', u, s)); CHECK_EQ(u, uint8_t(0x1D)); CHECK(!s);
  CHECK(asciiToKey('Z', u, s)); CHECK_EQ(u, uint8_t(0x1D)); CHECK(s);
  CHECK(asciiToKey('1', u, s)); CHECK_EQ(u, uint8_t(0x1E)); CHECK(!s);
  CHECK(asciiToKey('0', u, s)); CHECK_EQ(u, uint8_t(0x27)); CHECK(!s);
  CHECK(asciiToKey(' ', u, s)); CHECK_EQ(u, uint8_t(0x2C)); CHECK(!s);
}

TEST(keys_ascii_newline_tab) {
  uint8_t u = 0; bool s = true;
  CHECK(asciiToKey('\n', u, s)); CHECK_EQ(u, uint8_t(0x28)); CHECK(!s);
  s = true;
  CHECK(asciiToKey('\t', u, s)); CHECK_EQ(u, uint8_t(0x2B)); CHECK(!s);
  CHECK_EQ(KEY_ENTER, uint8_t(0x28));
  CHECK_EQ(KEY_TAB, uint8_t(0x2B));
}

TEST(keys_ascii_rejects_control_and_non_ascii) {
  uint8_t u; bool s;
  for (int i = 0; i < 0x20; i++) {
    if (i == '\n' || i == '\t') continue;
    if (asciiToKey(char(i), u, s)) std::printf("  control 0x%02x accepted\n", i);
    CHECK(!asciiToKey(char(i), u, s));
  }
  CHECK(!asciiToKey(char(0x7F), u, s));
  for (int i = 0x80; i <= 0xFF; i++) {
    if (asciiToKey(char(i), u, s)) std::printf("  byte 0x%02x accepted\n", i);
    CHECK(!asciiToKey(char(i), u, s));
  }
}

// ---------- keyByName ----------

TEST(keys_name_letters_digits) {
  for (char c = 'a'; c <= 'z'; c++) {
    char n[2] = {c, 0};
    CHECK_EQ(kbnv(n), uint8_t(0x04 + (c - 'a')));
    char N[2] = {char(c - 'a' + 'A'), 0};
    CHECK_EQ(kbnv(N), uint8_t(0x04 + (c - 'a')));
  }
  CHECK_EQ(kbnv("1"), uint8_t(0x1E));
  CHECK_EQ(kbnv("5"), uint8_t(0x22));
  CHECK_EQ(kbnv("9"), uint8_t(0x26));
  CHECK_EQ(kbnv("0"), uint8_t(0x27));
}

TEST(keys_name_function_keys) {
  CHECK_EQ(kbnv("f1"), uint8_t(0x3A));
  CHECK_EQ(kbnv("f2"), uint8_t(0x3B));
  CHECK_EQ(kbnv("f10"), uint8_t(0x43));
  CHECK_EQ(kbnv("f11"), uint8_t(0x44));
  CHECK_EQ(kbnv("f12"), uint8_t(0x45));
  CHECK_EQ(kbnv("f13"), uint8_t(0x68));
  CHECK_EQ(kbnv("f20"), uint8_t(0x6F));
  CHECK_EQ(kbnv("f24"), uint8_t(0x73));
  CHECK_EQ(kbnv("F4"), uint8_t(0x3D));
  CHECK_EQ(kbnv("F24"), uint8_t(0x73));
  // Full sweep against the usage table layout.
  for (int n = 1; n <= 24; n++) {
    char buf[16]; std::snprintf(buf, sizeof buf, "f%d", n);
    uint8_t want = n <= 12 ? uint8_t(0x3A + n - 1) : uint8_t(0x68 + n - 13);
    CHECK_EQ(kbnv(buf), want);
  }
}

TEST(keys_name_function_unknowns) {
  uint8_t u;
  CHECK(!kbn("f0", u));
  CHECK(!kbn("f25", u));
  CHECK(!kbn("f99", u));
  CHECK(!kbn("ff", u));
  CHECK(!kbn("f1x", u));
  CHECK(!kbn("f100", u));
  CHECK(!kbn("f-1", u));
  // A bare "f" is the letter.
  CHECK_EQ(kbnv("f"), uint8_t(0x09));
}

TEST(keys_name_keypad) {
  CHECK_EQ(kbnv("kp1"), uint8_t(0x59));
  CHECK_EQ(kbnv("kp2"), uint8_t(0x5A));
  CHECK_EQ(kbnv("kp5"), uint8_t(0x5D));
  CHECK_EQ(kbnv("kp9"), uint8_t(0x61));
  CHECK_EQ(kbnv("kp0"), uint8_t(0x62));
  CHECK_EQ(kbnv("KP3"), uint8_t(0x5B));
  CHECK_EQ(kbnv("Kp7"), uint8_t(0x5F));
  CHECK_EQ(kbnv("kpslash"), uint8_t(0x54));
  CHECK_EQ(kbnv("kpasterisk"), uint8_t(0x55));
  CHECK_EQ(kbnv("kpminus"), uint8_t(0x56));
  CHECK_EQ(kbnv("kpplus"), uint8_t(0x57));
  CHECK_EQ(kbnv("kpenter"), uint8_t(0x58));
  CHECK_EQ(kbnv("kpdot"), uint8_t(0x63));
  uint8_t u;
  CHECK(!kbn("kp", u));
  CHECK(!kbn("kp10", u));
  CHECK(!kbn("kpx", u));
}

TEST(keys_name_named_keys) {
  struct { const char* n; uint8_t u; } T[] = {
    {"enter", 0x28}, {"return", 0x28}, {"esc", 0x29}, {"escape", 0x29},
    {"backspace", 0x2A}, {"tab", 0x2B}, {"space", 0x2C}, {"minus", 0x2D},
    {"equal", 0x2E}, {"leftbracket", 0x2F}, {"rightbracket", 0x30},
    {"backslash", 0x31}, {"semicolon", 0x33}, {"quote", 0x34}, {"grave", 0x35},
    {"comma", 0x36}, {"period", 0x37}, {"slash", 0x38}, {"capslock", 0x39},
    {"printscreen", 0x46}, {"scrolllock", 0x47}, {"pause", 0x48},
    {"insert", 0x49}, {"home", 0x4A}, {"pageup", 0x4B}, {"delete", 0x4C},
    {"end", 0x4D}, {"pagedown", 0x4E}, {"right", 0x4F}, {"left", 0x50},
    {"down", 0x51}, {"up", 0x52}, {"numlock", 0x53}, {"menu", 0x65},
    {"application", 0x65}, {"mute", 0x7F}, {"volumeup", 0x80}, {"volumedown", 0x81},
  };
  for (auto& t : T) {
    uint8_t got = kbnv(t.n);
    if (got != t.u) std::printf("  %s: got 0x%02x want 0x%02x\n", t.n, got, t.u);
    CHECK_EQ(got, t.u);
  }
}

TEST(keys_name_case_insensitive) {
  CHECK_EQ(kbnv("ENTER"), uint8_t(0x28));
  CHECK_EQ(kbnv("Enter"), uint8_t(0x28));
  CHECK_EQ(kbnv("PageDown"), uint8_t(0x4E));
  CHECK_EQ(kbnv("ESC"), uint8_t(0x29));
  CHECK_EQ(kbnv("Space"), uint8_t(0x2C));
}

TEST(keys_name_unknowns) {
  uint8_t u = 0x77;
  CHECK(!kbn("", u));
  CHECK(!kbn("bogus", u));
  CHECK(!kbn("enterx", u));
  CHECK(!kbn("ente", u));
  CHECK(!kbn("ctrl", u));   // modifiers are not keys
  CHECK(!kbn(" enter", u));
  CHECK(!keyByName("enter", 0, u));
  // len is honoured: "enterprise" truncated to 5 is "enter".
  CHECK(keyByName("enterprise", 5, u)); CHECK_EQ(u, uint8_t(0x28));
}

// ---------- modByName ----------

TEST(keys_mod_names) {
  CHECK_EQ(mbnv("ctrl"), uint8_t(MOD_LCTRL));
  CHECK_EQ(mbnv("control"), uint8_t(MOD_LCTRL));
  CHECK_EQ(mbnv("shift"), uint8_t(MOD_LSHIFT));
  CHECK_EQ(mbnv("alt"), uint8_t(MOD_LALT));
  CHECK_EQ(mbnv("option"), uint8_t(MOD_LALT));
  CHECK_EQ(mbnv("gui"), uint8_t(MOD_LGUI));
  CHECK_EQ(mbnv("cmd"), uint8_t(MOD_LGUI));
  CHECK_EQ(mbnv("super"), uint8_t(MOD_LGUI));
  CHECK_EQ(mbnv("win"), uint8_t(MOD_LGUI));
  CHECK_EQ(mbnv("meta"), uint8_t(MOD_LGUI));
  CHECK_EQ(mbnv("rctrl"), uint8_t(MOD_RCTRL));
  CHECK_EQ(mbnv("rshift"), uint8_t(MOD_RSHIFT));
  CHECK_EQ(mbnv("ralt"), uint8_t(MOD_RALT));
  CHECK_EQ(mbnv("rgui"), uint8_t(MOD_RGUI));
  // HID bit layout
  CHECK_EQ(uint8_t(MOD_LCTRL), uint8_t(0x01));
  CHECK_EQ(uint8_t(MOD_LSHIFT), uint8_t(0x02));
  CHECK_EQ(uint8_t(MOD_LALT), uint8_t(0x04));
  CHECK_EQ(uint8_t(MOD_LGUI), uint8_t(0x08));
  CHECK_EQ(uint8_t(MOD_RCTRL), uint8_t(0x10));
  CHECK_EQ(uint8_t(MOD_RSHIFT), uint8_t(0x20));
  CHECK_EQ(uint8_t(MOD_RALT), uint8_t(0x40));
  CHECK_EQ(uint8_t(MOD_RGUI), uint8_t(0x80));
}

TEST(keys_mod_case_and_unknown) {
  CHECK_EQ(mbnv("CTRL"), uint8_t(MOD_LCTRL));
  CHECK_EQ(mbnv("Cmd"), uint8_t(MOD_LGUI));
  CHECK_EQ(mbnv("Shift"), uint8_t(MOD_LSHIFT));
  uint8_t b;
  CHECK(!mbn("", b));
  CHECK(!mbn("ctr", b));
  CHECK(!mbn("ctrlx", b));
  CHECK(!mbn("a", b));
  CHECK(!mbn("esc", b));
  CHECK(!modByName("ctrl", 0, b));
  CHECK(modByName("shiftlock", 5, b)); CHECK_EQ(b, uint8_t(MOD_LSHIFT));
}

// ---------- parseCombo ----------

TEST(keys_combo_ctrl_shift_esc) {
  Combo c; std::string e;
  CHECK(combo("ctrl+shift+esc", c, e));
  CHECK_EQ(c.mods, uint8_t(MOD_LCTRL | MOD_LSHIFT));
  CHECK_EQ(c.nkeys, uint8_t(1));
  CHECK_EQ(c.keys[0], uint8_t(0x29));
  CHECK_EQ(c.keys[1], uint8_t(0));
}

TEST(keys_combo_cmd_space) {
  Combo c; std::string e;
  CHECK(combo("cmd+space", c, e));
  CHECK_EQ(c.mods, uint8_t(MOD_LGUI));
  CHECK_EQ(c.nkeys, uint8_t(1));
  CHECK_EQ(c.keys[0], uint8_t(0x2C));
}

TEST(keys_combo_alt_f4) {
  Combo c; std::string e;
  CHECK(combo("alt+F4", c, e));
  CHECK_EQ(c.mods, uint8_t(MOD_LALT));
  CHECK_EQ(c.nkeys, uint8_t(1));
  CHECK_EQ(c.keys[0], uint8_t(0x3D));
}

TEST(keys_combo_letter_case_no_shift) {
  Combo a, b; std::string e;
  CHECK(combo("ctrl+A", a, e));
  CHECK(combo("ctrl+a", b, e));
  CHECK_EQ(a.mods, uint8_t(MOD_LCTRL));  // no shift added for an uppercase letter
  CHECK_EQ(a.nkeys, uint8_t(1));
  CHECK_EQ(a.keys[0], uint8_t(0x04));
  CHECK_EQ(a.mods, b.mods);
  CHECK_EQ(a.keys[0], b.keys[0]);
  Combo c;
  CHECK(combo("A", c, e));
  CHECK_EQ(c.mods, uint8_t(0));
  CHECK_EQ(c.keys[0], uint8_t(0x04));
}

TEST(keys_combo_shifted_symbol) {
  Combo c; std::string e;
  CHECK(combo("!", c, e));
  CHECK_EQ(c.mods, uint8_t(MOD_LSHIFT));
  CHECK_EQ(c.nkeys, uint8_t(1));
  CHECK_EQ(c.keys[0], uint8_t(0x1E));
  CHECK(combo("ctrl+?", c, e));
  CHECK_EQ(c.mods, uint8_t(MOD_LCTRL | MOD_LSHIFT));
  CHECK_EQ(c.keys[0], uint8_t(0x38));
  CHECK(combo("/", c, e));
  CHECK_EQ(c.mods, uint8_t(0));
  CHECK_EQ(c.keys[0], uint8_t(0x38));
}

TEST(keys_combo_plus_key) {
  Combo c; std::string e;
  CHECK(combo("ctrl++", c, e));
  CHECK_EQ(c.mods, uint8_t(MOD_LCTRL | MOD_LSHIFT));  // '+' = shift + '='
  CHECK_EQ(c.nkeys, uint8_t(1));
  CHECK_EQ(c.keys[0], uint8_t(0x2E));
  Combo d;
  CHECK(combo("+", d, e));
  CHECK_EQ(d.mods, uint8_t(MOD_LSHIFT));
  CHECK_EQ(d.keys[0], uint8_t(0x2E));
  Combo f;
  CHECK(combo("ctrl+=", f, e));
  CHECK_EQ(f.mods, uint8_t(MOD_LCTRL));
  CHECK_EQ(f.keys[0], uint8_t(0x2E));
}

TEST(keys_combo_duplicates_collapsed) {
  Combo c; std::string e;
  CHECK(combo("a+a", c, e));
  CHECK_EQ(c.nkeys, uint8_t(1));
  CHECK_EQ(c.keys[0], uint8_t(0x04));
  CHECK(combo("ctrl+a+A+b", c, e));
  CHECK_EQ(c.nkeys, uint8_t(2));
  CHECK_EQ(c.keys[0], uint8_t(0x04));
  CHECK_EQ(c.keys[1], uint8_t(0x05));
  CHECK(combo("ctrl+ctrl+control+x", c, e));
  CHECK_EQ(c.mods, uint8_t(MOD_LCTRL));
  CHECK_EQ(c.nkeys, uint8_t(1));
  CHECK(combo("enter+return", c, e));
  CHECK_EQ(c.nkeys, uint8_t(1));
  CHECK_EQ(c.keys[0], uint8_t(0x28));
  // Seven tokens but only six distinct keys is fine.
  CHECK(combo("a+b+c+d+e+f+a", c, e));
  CHECK_EQ(c.nkeys, uint8_t(6));
}

TEST(keys_combo_six_keys_ok_seven_fail) {
  Combo c; std::string e;
  CHECK(combo("ctrl+a+b+c+d+e+f", c, e));
  CHECK_EQ(c.nkeys, uint8_t(6));
  const uint8_t want[6] = {0x04, 0x05, 0x06, 0x07, 0x08, 0x09};
  for (int i = 0; i < 6; i++) CHECK_EQ(c.keys[i], want[i]);
  CHECK(!combo("a+b+c+d+e+f+g", c, e));
  CHECK(!e.empty());
  CHECK(comboIsEmpty(c));
}

TEST(keys_combo_errors) {
  Combo c; std::string e;
  c.mods = 0xFF; c.nkeys = 3;
  CHECK(!combo("ctrl+", c, e)); CHECK(!e.empty()); CHECK(comboIsEmpty(c));
  CHECK(!combo("", c, e)); CHECK(!e.empty()); CHECK(comboIsEmpty(c));
  CHECK(!combo("ctrl+bogus", c, e)); CHECK(!e.empty()); CHECK(comboIsEmpty(c));
  CHECK(!combo("bogus", c, e)); CHECK(!e.empty());
  CHECK(!combo("   ", c, e)); CHECK(!e.empty());
  CHECK(!combo("f25", c, e)); CHECK(!e.empty());
  CHECK(!combo("ctrl+\x01", c, e)); CHECK(!e.empty());
  // nullptr input and nullptr err pointer are tolerated
  CHECK(!parseCombo(nullptr, c, nullptr));
  CHECK(!parseCombo("ctrl+", c, nullptr));
  CHECK(parseCombo("ctrl+c", c, nullptr));
}

TEST(keys_combo_whitespace) {
  Combo c; std::string e;
  CHECK(combo(" ctrl + shift + esc ", c, e));
  CHECK_EQ(c.mods, uint8_t(MOD_LCTRL | MOD_LSHIFT));
  CHECK_EQ(c.nkeys, uint8_t(1));
  CHECK_EQ(c.keys[0], uint8_t(0x29));
  CHECK(combo("cmd +  space", c, e));
  CHECK_EQ(c.mods, uint8_t(MOD_LGUI));
  CHECK_EQ(c.keys[0], uint8_t(0x2C));
}

TEST(keys_combo_modifiers_only) {
  Combo c; std::string e;
  CHECK(combo("ctrl+shift", c, e));
  CHECK_EQ(c.mods, uint8_t(MOD_LCTRL | MOD_LSHIFT));
  CHECK_EQ(c.nkeys, uint8_t(0));
  CHECK(combo("cmd", c, e));
  CHECK_EQ(c.mods, uint8_t(MOD_LGUI));
  CHECK_EQ(c.nkeys, uint8_t(0));
  CHECK(combo("rctrl+ralt+rshift+rgui", c, e));
  CHECK_EQ(c.mods, uint8_t(MOD_RCTRL | MOD_RALT | MOD_RSHIFT | MOD_RGUI));
}

TEST(keys_combo_case_insensitive_names) {
  Combo c; std::string e;
  CHECK(combo("CTRL+SHIFT+ESC", c, e));
  CHECK_EQ(c.mods, uint8_t(MOD_LCTRL | MOD_LSHIFT));
  CHECK_EQ(c.keys[0], uint8_t(0x29));
  CHECK(combo("Cmd+Tab", c, e));
  CHECK_EQ(c.mods, uint8_t(MOD_LGUI));
  CHECK_EQ(c.keys[0], uint8_t(0x2B));
}

TEST(keys_combo_resets_output) {
  Combo c; std::string e;
  CHECK(combo("ctrl+shift+a+b", c, e));
  CHECK(combo("x", c, e));
  CHECK_EQ(c.mods, uint8_t(0));
  CHECK_EQ(c.nkeys, uint8_t(1));
  CHECK_EQ(c.keys[0], uint8_t(0x1B));
  CHECK_EQ(c.keys[1], uint8_t(0));
}
