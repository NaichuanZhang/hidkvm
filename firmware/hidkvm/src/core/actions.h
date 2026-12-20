// Command model: JSON -> validated Action list -> HID reports through a HidSink.
// Pure C++ + ArduinoJson (header-only), unit-tested on the host in test/.
#pragma once
#include <stdint.h>
#include <string>
#include <vector>
#include "keys.h"

namespace hk {

const size_t MAX_STEPS = 64;
const size_t MAX_TEXT_TOTAL = 4096;  // characters typed per request
const uint32_t MAX_WAIT_MS = 10000;  // one wait step
const uint32_t MAX_WAIT_TOTAL_MS = 30000;
const uint16_t HID_MAX = 32767;      // absolute pointer logical range 0..32767

enum Button : uint8_t { BTN_LEFT = 0x01, BTN_RIGHT = 0x02, BTN_MIDDLE = 0x04, BTN_BACK = 0x08, BTN_FORWARD = 0x10 };

enum class Op : uint8_t { Text, Key, Move, MoveRel, Click, Down, Up, Scroll, Wait, Release };

struct Action {
  Op op = Op::Wait;
  std::string text;       // Text
  Combo combo;            // Key
  std::string comboSrc;   // Key, as written (for logs)
  bool hasPos = false;    // Move / Click / Down / Up
  int32_t x = 0, y = 0;   // pixels, or HID units when hid == true
  bool hid = false;       // coordinates already in 0..32767
  int32_t dx = 0, dy = 0; // MoveRel, Scroll
  uint8_t button = BTN_LEFT;
  uint8_t count = 1;      // Click: 1..3
  uint32_t ms = 0;        // Wait; Key: hold time (0 = default)
};

struct Screen { int32_t w = 1920, h = 1080; };

// Accepts {"steps":[step,...]} or a single step object. Step examples:
//   {"op":"type","text":"hello\n"}       {"op":"key","keys":"ctrl+shift+t"}  (+ "hold_ms":200)
//   {"op":"move","x":100,"y":200}        {"op":"moverel","dx":-40,"dy":10}
//   {"op":"click","x":100,"y":200,"button":"left","count":2}
//   {"op":"down","button":"left"}        {"op":"up","button":"left"}
//   {"op":"scroll","dy":-3}  (+ = up, notches, -200..200)    {"op":"wait","ms":250}
//   {"op":"release"}
// Add "space":"hid" to a step to pass x/y in 0..32767 instead of pixels.
bool parseRequest(const char* json, size_t len, const Screen& screen,
                  std::vector<Action>& out, std::string& err);

// Masked one-line description for logs and the screen (never the typed text).
std::string summarize(const Action& a);

// Scale a pixel coordinate on an axis of `extent` pixels to 0..32767.
uint16_t pxToHid(int32_t px, int32_t extent);

class HidSink {
 public:
  virtual ~HidSink() {}
  virtual bool keyboard(uint8_t mods, const uint8_t keys[6]) = 0;
  // The absolute pointer carries position only. Buttons and the wheel always go through
  // the relative mouse: hosts merge or drop buttons declared in two pointer collections
  // (Linux maps the second set to nothing), so one owner for buttons keeps drags sane.
  virtual bool mouseAbs(uint16_t x, uint16_t y) = 0;
  virtual bool mouseRel(uint8_t buttons, int8_t dx, int8_t dy, int8_t wheel) = 0;
  virtual void sleepMs(uint32_t ms) = 0;
  // Checked between reports; true aborts the run (pause / kill switch).
  virtual bool cancelled() { return false; }
};

struct Timing {
  uint32_t keyDownMs = 12;  // per typed character, key held
  uint32_t keyUpMs = 12;    // per typed character, gap after release
  uint32_t comboHoldMs = 40;
  uint32_t clickHoldMs = 30;
  uint32_t clickGapMs = 60;  // between clicks of a double click
  uint32_t scrollGapMs = 20; // between wheel notches
  uint32_t capsHoldMs = 120; // default hold for Caps Lock (macOS needs >= 100)
};

// How the target treats input, where operating systems differ.
struct Host {
  // Flip the wheel, so +dy always means "show what is above". macOS with natural
  // scrolling (its default) inverts the wheel; Linux and Windows do not.
  bool invertScroll = false;
};

struct RunResult {
  bool ok = true;
  size_t done = 0;        // steps completed
  std::string err;
};

class Executor {
 public:
  Executor(HidSink& sink, Screen screen, Timing t = Timing(), Host h = Host())
      : sink_(sink), screen_(screen), t_(t), host_(h) {}
  RunResult run(const std::vector<Action>& actions);
  // Always leaves no key or button held.
  void releaseAll();
  bool hasAbs() const { return hasAbs_; }
  uint16_t absX() const { return ax_; }
  uint16_t absY() const { return ay_; }

 private:
  bool step(const Action& a, std::string& err);
  bool typeText(const std::string& s, std::string& err);
  bool pressCombo(const Combo& c, uint32_t holdMs = 0);
  bool moveTo(const Action& a);
  bool sendButtons();
  bool sleep(uint32_t ms);
  void resolve(const Action& a, uint16_t& hx, uint16_t& hy) const;

  HidSink& sink_;
  Screen screen_;
  Timing t_;
  Host host_;
  uint8_t buttons_ = 0;
  bool hasAbs_ = false;
  uint16_t ax_ = 0, ay_ = 0;
};

}  // namespace hk
