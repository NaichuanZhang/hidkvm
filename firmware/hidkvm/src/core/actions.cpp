#include "actions.h"
#include <ArduinoJson.h>
#include <stdio.h>
#include <string.h>

namespace hk {

namespace {

bool buttonByName(const char* s, uint8_t& b) {
  if (!s || !strcmp(s, "left")) { b = BTN_LEFT; return true; }
  if (!strcmp(s, "right")) { b = BTN_RIGHT; return true; }
  if (!strcmp(s, "middle")) { b = BTN_MIDDLE; return true; }
  if (!strcmp(s, "back")) { b = BTN_BACK; return true; }
  if (!strcmp(s, "forward")) { b = BTN_FORWARD; return true; }
  return false;
}

const char* buttonName(uint8_t b) {
  switch (b) {
    case BTN_LEFT: return "left";
    case BTN_RIGHT: return "right";
    case BTN_MIDDLE: return "middle";
    case BTN_BACK: return "back";
    case BTN_FORWARD: return "forward";
  }
  return "?";
}

bool getInt(JsonVariantConst v, int32_t lo, int32_t hi, int32_t& out) {
  if (!v.is<long>()) return false;
  long n = v.as<long>();
  if (n < lo || n > hi) return false;
  out = int32_t(n);
  return true;
}

struct Ctx {
  const Screen& screen;
  size_t textTotal = 0;
  uint32_t waitTotal = 0;
};

// Optional x/y pair. Returns false (with err) when present but invalid.
bool parsePos(JsonObjectConst o, const Ctx& c, Action& a, std::string& err) {
  bool hx = !o["x"].isNull(), hy = !o["y"].isNull();
  if (!hx && !hy) return true;
  if (hx != hy) { err = "x and y must be given together"; return false; }
  if (!o["space"].isNull() && !o["space"].is<const char*>()) { err = "space must be px or hid"; return false; }
  const char* space = o["space"] | "px";
  if (!strcmp(space, "hid")) {
    a.hid = true;
    if (!getInt(o["x"], 0, HID_MAX, a.x) || !getInt(o["y"], 0, HID_MAX, a.y)) {
      err = "x/y must be integers in 0..32767 for space=hid";
      return false;
    }
  } else if (!strcmp(space, "px")) {
    if (!getInt(o["x"], 0, c.screen.w - 1, a.x) || !getInt(o["y"], 0, c.screen.h - 1, a.y)) {
      char buf[96];
      snprintf(buf, sizeof buf, "x/y must be integers inside the %ldx%ld screen",
               long(c.screen.w), long(c.screen.h));
      err = buf;
      return false;
    }
  } else {
    err = "space must be px or hid";
    return false;
  }
  a.hasPos = true;
  return true;
}

bool parseStep(JsonVariantConst v, Ctx& c, Action& a, std::string& err) {
  if (!v.is<JsonObjectConst>()) { err = "step must be an object"; return false; }
  JsonObjectConst o = v.as<JsonObjectConst>();
  const char* op = o["op"] | (const char*)nullptr;
  if (!op) { err = "missing op"; return false; }

  if (!strcmp(op, "type")) {
    a.op = Op::Text;
    const char* t = o["text"] | (const char*)nullptr;
    if (!t || !*t) { err = "type needs non-empty text"; return false; }
    for (size_t i = 0; t[i]; i++) {
      uint8_t u; bool sh;
      if (!asciiToKey(t[i], u, sh)) {
        char buf[80];
        snprintf(buf, sizeof buf, "unsupported character 0x%02x at index %u (US ASCII only)",
                 (unsigned)(uint8_t)t[i], (unsigned)i);
        err = buf;
        return false;
      }
    }
    a.text = t;
    c.textTotal += a.text.size();
    if (c.textTotal > MAX_TEXT_TOTAL) { err = "too much text in one request (max 4096)"; return false; }
    return true;
  }
  if (!strcmp(op, "key")) {
    a.op = Op::Key;
    const char* k = o["keys"] | (const char*)nullptr;
    const char* e = "";
    if (!k || !parseCombo(k, a.combo, &e)) { err = std::string("key: ") + (k ? e : "missing keys"); return false; }
    a.comboSrc = k;
    // hold_ms: how long the keys stay down. macOS ignores a short Caps Lock press, and
    // long-press menus need a real hold. Counted against the request's wait budget.
    if (!o["hold_ms"].isNull()) {
      int32_t h = 0;
      if (!getInt(o["hold_ms"], 1, int32_t(MAX_WAIT_MS), h)) { err = "hold_ms must be 1..10000"; return false; }
      a.ms = uint32_t(h);
      c.waitTotal += a.ms;
      if (c.waitTotal > MAX_WAIT_TOTAL_MS) { err = "total wait over 30000 ms"; return false; }
    }
    return true;
  }
  if (!strcmp(op, "move")) {
    a.op = Op::Move;
    if (!parsePos(o, c, a, err)) return false;
    if (!a.hasPos) { err = "move needs x and y"; return false; }
    return true;
  }
  if (!strcmp(op, "click") || !strcmp(op, "down") || !strcmp(op, "up")) {
    a.op = !strcmp(op, "click") ? Op::Click : !strcmp(op, "down") ? Op::Down : Op::Up;
    if (!o["button"].isNull() && !o["button"].is<const char*>()) { err = "button must be a string"; return false; }
    if (!buttonByName(o["button"] | (const char*)nullptr, a.button)) { err = "unknown button"; return false; }
    if (!parsePos(o, c, a, err)) return false;
    if (a.op == Op::Click) {
      int32_t n = 1;
      if (!o["count"].isNull() && !getInt(o["count"], 1, 3, n)) { err = "count must be 1..3"; return false; }
      a.count = uint8_t(n);
    }
    return true;
  }
  if (!strcmp(op, "moverel")) {
    a.op = Op::MoveRel;
    bool any = false;
    if (!o["dx"].isNull()) { if (!getInt(o["dx"], -10000, 10000, a.dx)) { err = "dx must be -10000..10000"; return false; } any = true; }
    if (!o["dy"].isNull()) { if (!getInt(o["dy"], -10000, 10000, a.dy)) { err = "dy must be -10000..10000"; return false; } any = true; }
    if (!any) { err = "moverel needs dx and/or dy"; return false; }
    return true;
  }
  if (!strcmp(op, "scroll")) {
    a.op = Op::Scroll;
    if (!getInt(o["dy"], -200, 200, a.dy) || a.dy == 0) { err = "scroll needs non-zero dy in -200..200"; return false; }
    return true;
  }
  if (!strcmp(op, "wait")) {
    a.op = Op::Wait;
    int32_t ms;
    if (!getInt(o["ms"], 0, int32_t(MAX_WAIT_MS), ms)) { err = "wait ms must be 0..10000"; return false; }
    a.ms = uint32_t(ms);
    c.waitTotal += a.ms;
    if (c.waitTotal > MAX_WAIT_TOTAL_MS) { err = "total wait over 30000 ms"; return false; }
    return true;
  }
  if (!strcmp(op, "release")) { a.op = Op::Release; return true; }
  err = std::string("unknown op: ") + op;
  return false;
}

}  // namespace

uint16_t pxToHid(int32_t px, int32_t extent) {
  if (extent <= 1) return 0;
  if (px < 0) px = 0;
  if (px > extent - 1) px = extent - 1;
  return uint16_t((uint64_t(px) * HID_MAX + uint64_t(extent - 1) / 2) / uint64_t(extent - 1));
}

bool parseRequest(const char* json, size_t len, const Screen& screen,
                  std::vector<Action>& out, std::string& err) {
  out.clear();
  JsonDocument doc;
  DeserializationError de = deserializeJson(doc, json, len);
  if (de) { err = std::string("invalid JSON: ") + de.c_str(); return false; }
  Ctx c{screen};
  JsonVariantConst root = doc.as<JsonVariantConst>();
  if (!root.is<JsonObjectConst>()) { err = "request must be a JSON object"; return false; }
  JsonVariantConst steps = root["steps"];
  if (steps.isNull()) {
    Action a;
    if (!parseStep(root, c, a, err)) return false;
    out.push_back(a);
    return true;
  }
  if (!steps.is<JsonArrayConst>()) { err = "steps must be an array"; return false; }
  JsonArrayConst arr = steps.as<JsonArrayConst>();
  if (arr.size() == 0) { err = "steps is empty"; return false; }
  if (arr.size() > MAX_STEPS) { err = "too many steps (max 64)"; return false; }
  size_t i = 0;
  for (JsonVariantConst v : arr) {
    Action a;
    if (!parseStep(v, c, a, err)) {
      err = "step " + std::to_string(i) + ": " + err;
      out.clear();
      return false;
    }
    out.push_back(a);
    i++;
  }
  return true;
}

std::string summarize(const Action& a) {
  char buf[96];
  const char* sp = a.hid ? " hid" : "";
  switch (a.op) {
    case Op::Text: snprintf(buf, sizeof buf, "type (%u chars)", (unsigned)a.text.size()); break;
    case Op::Key: snprintf(buf, sizeof buf, "key %.60s", a.comboSrc.c_str()); break;
    case Op::Move: snprintf(buf, sizeof buf, "move %ld,%ld%s", long(a.x), long(a.y), sp); break;
    case Op::MoveRel: snprintf(buf, sizeof buf, "moverel %ld,%ld", long(a.dx), long(a.dy)); break;
    case Op::Click:
      if (a.hasPos) snprintf(buf, sizeof buf, "click %s %ld,%ld%s x%u", buttonName(a.button), long(a.x), long(a.y), sp, a.count);
      else snprintf(buf, sizeof buf, "click %s x%u", buttonName(a.button), a.count);
      break;
    case Op::Down: snprintf(buf, sizeof buf, "down %s", buttonName(a.button)); break;
    case Op::Up: snprintf(buf, sizeof buf, "up %s", buttonName(a.button)); break;
    case Op::Scroll: snprintf(buf, sizeof buf, "scroll %ld", long(a.dy)); break;
    case Op::Wait: snprintf(buf, sizeof buf, "wait %lums", (unsigned long)a.ms); break;
    case Op::Release: snprintf(buf, sizeof buf, "release"); break;
  }
  return buf;
}

// ---- Executor ----

static const uint8_t NOKEYS[6] = {0, 0, 0, 0, 0, 0};

bool Executor::sleep(uint32_t ms) {
  while (ms > 0) {
    if (sink_.cancelled()) return false;
    uint32_t chunk = ms > 50 ? 50 : ms;
    sink_.sleepMs(chunk);
    ms -= chunk;
  }
  return !sink_.cancelled();
}

void Executor::resolve(const Action& a, uint16_t& hx, uint16_t& hy) const {
  if (a.hid) { hx = uint16_t(a.x); hy = uint16_t(a.y); return; }
  hx = pxToHid(a.x, screen_.w);
  hy = pxToHid(a.y, screen_.h);
}

bool Executor::moveTo(const Action& a) {
  uint16_t hx, hy;
  resolve(a, hx, hy);
  if (!sink_.mouseAbs(hx, hy)) return false;
  hasAbs_ = true;
  ax_ = hx;
  ay_ = hy;
  return true;
}

bool Executor::sendButtons() { return sink_.mouseRel(buttons_, 0, 0, 0); }

bool Executor::pressCombo(const Combo& c, uint32_t holdMs) {
  if (c.mods) {
    if (!sink_.keyboard(c.mods, NOKEYS)) return false;
    if (!sleep(10)) return false;
  }
  uint8_t keys[6] = {0};
  for (uint8_t i = 0; i < c.nkeys; i++) keys[i] = c.keys[i];
  if (!sink_.keyboard(c.mods, keys)) return false;
  if (!holdMs) {
    holdMs = t_.comboHoldMs;
    // macOS ignores a Caps Lock press shorter than ~100 ms (accidental-press guard).
    for (uint8_t i = 0; i < c.nkeys; i++) if (c.keys[i] == 0x39 && holdMs < t_.capsHoldMs) holdMs = t_.capsHoldMs;
  }
  if (!sleep(holdMs)) return false;
  if (c.mods) {
    if (!sink_.keyboard(c.mods, NOKEYS)) return false;
    if (!sleep(10)) return false;
  }
  return sink_.keyboard(0, NOKEYS);
}

bool Executor::typeText(const std::string& s, std::string& err) {
  for (char ch : s) {
    uint8_t u; bool shift;
    if (!asciiToKey(ch, u, shift)) { err = "unsupported character"; return false; }
    uint8_t keys[6] = {u, 0, 0, 0, 0, 0};
    uint8_t mods = shift ? MOD_LSHIFT : 0;
    if (shift && !sink_.keyboard(mods, NOKEYS)) { err = "output not ready"; return false; }
    if (!sink_.keyboard(mods, keys)) { err = "output not ready"; return false; }
    if (!sleep(t_.keyDownMs)) { err = "paused"; return false; }
    if (!sink_.keyboard(0, NOKEYS)) { err = "output not ready"; return false; }
    if (!sleep(t_.keyUpMs)) { err = "paused"; return false; }
  }
  return true;
}

bool Executor::step(const Action& a, std::string& err) {
  const char* NR = "output not ready";
  switch (a.op) {
    case Op::Text:
      return typeText(a.text, err);
    case Op::Key:
      if (!pressCombo(a.combo, a.ms)) { err = sink_.cancelled() ? "paused" : NR; return false; }
      return true;
    case Op::Move:
      if (!moveTo(a)) { err = NR; return false; }
      return true;
    case Op::MoveRel: {
      int32_t dx = a.dx, dy = a.dy;
      while (dx || dy) {
        int8_t cx = int8_t(dx > 127 ? 127 : dx < -127 ? -127 : dx);
        int8_t cy = int8_t(dy > 127 ? 127 : dy < -127 ? -127 : dy);
        if (!sink_.mouseRel(buttons_, cx, cy, 0)) { err = NR; return false; }
        dx -= cx;
        dy -= cy;
        if ((dx || dy) && !sleep(4)) { err = "paused"; return false; }
      }
      hasAbs_ = false;  // the absolute position is no longer known
      return true;
    }
    case Op::Click:
      if (a.hasPos) {
        if (!moveTo(a)) { err = NR; return false; }
        if (!sleep(20)) { err = "paused"; return false; }
      }
      for (uint8_t i = 0; i < a.count; i++) {
        buttons_ |= a.button;
        if (!sendButtons()) { err = NR; return false; }
        if (!sleep(t_.clickHoldMs)) { err = "paused"; return false; }
        buttons_ &= uint8_t(~a.button);
        if (!sendButtons()) { err = NR; return false; }
        if (i + 1 < a.count && !sleep(t_.clickGapMs)) { err = "paused"; return false; }
      }
      return true;
    case Op::Down:
    case Op::Up:
      if (a.hasPos && !moveTo(a)) { err = NR; return false; }
      if (a.op == Op::Down) buttons_ |= a.button; else buttons_ &= uint8_t(~a.button);
      if (!sendButtons()) { err = NR; return false; }
      return true;
    case Op::Scroll: {
      // One notch per report: macOS reads any wheel value as a single notch, so a
      // report of -3 would scroll once there. Linux and Windows count them the same.
      int8_t notch = int8_t((a.dy > 0) != host_.invertScroll ? 1 : -1);
      for (int32_t n = a.dy > 0 ? a.dy : -a.dy; n > 0; n--) {
        if (!sink_.mouseRel(buttons_, 0, 0, notch)) { err = NR; return false; }
        if (n > 1 && !sleep(t_.scrollGapMs)) { err = "paused"; return false; }
      }
      return true;
    }
    case Op::Wait:
      if (!sleep(a.ms)) { err = "paused"; return false; }
      return true;
    case Op::Release:
      releaseAll();
      return true;
  }
  err = "bad op";
  return false;
}

void Executor::releaseAll() {
  sink_.keyboard(0, NOKEYS);
  buttons_ = 0;
  sendButtons();
}

RunResult Executor::run(const std::vector<Action>& actions) {
  RunResult r;
  for (const Action& a : actions) {
    if (sink_.cancelled()) { r.ok = false; r.err = "paused"; break; }
    std::string err;
    if (!step(a, err)) { r.ok = false; r.err = "step " + std::to_string(r.done) + ": " + err; break; }
    r.done++;
  }
  if (!r.ok) releaseAll();
  return r;
}

}  // namespace hk
