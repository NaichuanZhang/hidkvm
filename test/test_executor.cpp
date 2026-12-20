// Executor: Action list -> HID report sequence, against a recording FakeSink.
#include "minitest.h"
#include "actions.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
using namespace hk;

namespace {

enum class R { Kbd, Abs, Rel };

struct Report {
  R type;
  uint8_t mods = 0;
  uint8_t keys[6] = {0};
  uint8_t buttons = 0;
  uint16_t x = 0, y = 0;
  int8_t dx = 0, dy = 0, wheel = 0;
  uint32_t at = 0;  // virtual time when sent
};

struct FakeSink : HidSink {
  std::vector<Report> r;
  uint32_t now = 0;
  size_t cancelAfter = SIZE_MAX;   // cancelled() once this many reports were sent
  uint32_t cancelAtMs = UINT32_MAX;
  bool failKbd = false, failAbs = false, failRel = false;
  bool cancelFlag = false;

  bool keyboard(uint8_t mods, const uint8_t keys[6]) override {
    Report x; x.type = R::Kbd; x.mods = mods; std::memcpy(x.keys, keys, 6); x.at = now;
    r.push_back(x);
    return !failKbd;
  }
  bool mouseAbs(uint16_t px, uint16_t py) override {
    Report x; x.type = R::Abs; x.x = px; x.y = py; x.at = now;
    r.push_back(x);
    return !failAbs;
  }
  bool mouseRel(uint8_t b, int8_t dx, int8_t dy, int8_t w) override {
    Report x; x.type = R::Rel; x.buttons = b; x.dx = dx; x.dy = dy; x.wheel = w; x.at = now;
    r.push_back(x);
    return !failRel;
  }
  void sleepMs(uint32_t ms) override { now += ms; }
  bool cancelled() override { return cancelFlag || r.size() >= cancelAfter || now >= cancelAtMs; }

  std::vector<Report> of(R t) const { std::vector<Report> o; for (auto& x : r) if (x.type == t) o.push_back(x); return o; }
  const Report* lastKbd() const { for (size_t i = r.size(); i-- > 0;) if (r[i].type == R::Kbd) return &r[i]; return nullptr; }
  // Buttons live only on the relative device, so "last mouse button state" = last Rel report.
  const Report* lastMouse() const { for (size_t i = r.size(); i-- > 0;) if (r[i].type == R::Rel) return &r[i]; return nullptr; }
};

bool isKbd(const Report& x, uint8_t mods, std::vector<uint8_t> keys) {
  if (x.type != R::Kbd || x.mods != mods) return false;
  keys.resize(6, 0);
  for (int i = 0; i < 6; i++) if (x.keys[i] != keys[i]) return false;
  return true;
}
bool allUp(const Report& x) { return isKbd(x, 0, {}); }
bool isAbs(const Report& x, uint16_t px, uint16_t py) { return x.type == R::Abs && x.x == px && x.y == py; }
bool isBtn(const Report& x, uint8_t b) { return x.type == R::Rel && x.buttons == b && x.dx == 0 && x.dy == 0 && x.wheel == 0; }

std::vector<Action> P(const std::string& j, Screen s = Screen()) {
  std::vector<Action> v; std::string err;
  if (!parseRequest(j.c_str(), j.size(), s, v, err)) std::printf("  parse failed: %s (%s)\n", err.c_str(), j.c_str());
  return v;
}

void dump(const FakeSink& s) {
  for (auto& x : s.r) {
    if (x.type == R::Kbd) std::printf("    K mods=%02x keys=%02x %02x %02x @%u\n", x.mods, x.keys[0], x.keys[1], x.keys[2], x.at);
    else if (x.type == R::Abs) std::printf("    A %u,%u @%u\n", x.x, x.y, x.at);
    else std::printf("    R b=%02x %d,%d w=%d @%u\n", x.buttons, x.dx, x.dy, x.wheel, x.at);
  }
}

}  // namespace

// ---------- typing ----------

TEST(exec_type_lower_upper) {
  FakeSink s; Executor ex(s, Screen());
  RunResult rr = ex.run(P("{\"op\":\"type\",\"text\":\"aA\"}"));
  CHECK(rr.ok);
  CHECK_EQ(rr.done, size_t(1));
  CHECK_EQ(s.r.size(), size_t(5));
  if (s.r.size() == 5) {
    CHECK(isKbd(s.r[0], 0, {0x04}));           // a down
    CHECK(allUp(s.r[1]));                      // a up
    CHECK(isKbd(s.r[2], MOD_LSHIFT, {}));      // shift alone first
    CHECK(isKbd(s.r[3], MOD_LSHIFT, {0x04}));  // shift + a
    CHECK(allUp(s.r[4]));                      // all up
  } else dump(s);
  // key held for keyDownMs then gap keyUpMs, per character
  Timing t;
  CHECK_EQ(s.now, 2 * (t.keyDownMs + t.keyUpMs));
  CHECK(s.r[1].at - s.r[0].at >= t.keyDownMs);
}

TEST(exec_type_repeated_char_released_between) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"op\":\"type\",\"text\":\"aa\"}")).ok);
  CHECK_EQ(s.r.size(), size_t(4));
  if (s.r.size() == 4) {
    CHECK(isKbd(s.r[0], 0, {0x04}));
    CHECK(allUp(s.r[1]));
    CHECK(isKbd(s.r[2], 0, {0x04}));
    CHECK(allUp(s.r[3]));
  }
  FakeSink s2; Executor ex2(s2, Screen());
  CHECK(ex2.run(P("{\"op\":\"type\",\"text\":\"!!\"}")).ok);
  // never two consecutive reports with the same key held (host would see no new press)
  for (size_t i = 1; i < s2.r.size(); i++)
    CHECK(!(s2.r[i].keys[0] && s2.r[i].keys[0] == s2.r[i - 1].keys[0]));
  CHECK(allUp(s2.r.back()));
}

TEST(exec_type_enter_tab_shifted_symbols) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"op\":\"type\",\"text\":\"\\n\\t@\"}")).ok);
  std::vector<Report> down;
  for (auto& x : s.r) if (x.keys[0]) down.push_back(x);
  CHECK_EQ(down.size(), size_t(3));
  if (down.size() == 3) {
    CHECK(isKbd(down[0], 0, {0x28}));
    CHECK(isKbd(down[1], 0, {0x2B}));
    CHECK(isKbd(down[2], MOD_LSHIFT, {0x1F}));
  }
  CHECK(allUp(s.r.back()));
  CHECK(s.of(R::Abs).empty());
  CHECK(s.of(R::Rel).empty());
}

// ---------- key combos ----------

TEST(exec_combo_order) {
  FakeSink s; Executor ex(s, Screen());
  RunResult rr = ex.run(P("{\"op\":\"key\",\"keys\":\"ctrl+shift+esc\"}"));
  CHECK(rr.ok);
  const uint8_t m = MOD_LCTRL | MOD_LSHIFT;
  CHECK_EQ(s.r.size(), size_t(4));
  if (s.r.size() == 4) {
    CHECK(isKbd(s.r[0], m, {}));
    CHECK(isKbd(s.r[1], m, {0x29}));
    CHECK(isKbd(s.r[2], m, {}));
    CHECK(allUp(s.r[3]));
    Timing t;
    CHECK(s.r[2].at - s.r[1].at >= t.comboHoldMs);
  } else dump(s);
}

TEST(exec_combo_no_mods) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"op\":\"key\",\"keys\":\"enter\"}")).ok);
  CHECK_EQ(s.r.size(), size_t(2));
  if (s.r.size() == 2) {
    CHECK(isKbd(s.r[0], 0, {0x28}));
    CHECK(allUp(s.r[1]));
  }
}

TEST(exec_combo_multi_key) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"op\":\"key\",\"keys\":\"a+b+c\"}")).ok);
  CHECK(!s.r.empty());
  CHECK(isKbd(s.r[0], 0, {0x04, 0x05, 0x06}));
  CHECK(allUp(s.r.back()));
}

TEST(exec_combo_mods_only) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"op\":\"key\",\"keys\":\"cmd\"}")).ok);
  CHECK(!s.r.empty());
  CHECK(isKbd(s.r[0], MOD_LGUI, {}));
  CHECK(allUp(s.r.back()));
  for (auto& x : s.r) CHECK(x.keys[0] == 0);
}

// ---------- mouse ----------

TEST(exec_click_at_position_abs_then_rel_buttons) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"op\":\"click\",\"x\":5000,\"y\":6000,\"space\":\"hid\"}")).ok);
  CHECK_EQ(s.r.size(), size_t(3));
  if (s.r.size() == 3) {
    CHECK(isAbs(s.r[0], 5000, 6000));   // position only
    CHECK(isBtn(s.r[1], BTN_LEFT));     // press on the relative device, no motion
    CHECK(isBtn(s.r[2], 0));            // release
    Timing t;
    CHECK(s.r[2].at - s.r[1].at >= t.clickHoldMs);
  } else dump(s);
  CHECK(ex.hasAbs());
  CHECK_EQ(ex.absX(), uint16_t(5000));
  CHECK_EQ(ex.absY(), uint16_t(6000));
}

TEST(exec_click_pixels_scaled) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"op\":\"click\",\"x\":1919,\"y\":0,\"button\":\"right\"}")).ok);
  CHECK(!s.r.empty());
  CHECK(s.r[0].type == R::Abs);
  CHECK_EQ(s.r[0].x, uint16_t(32767));
  CHECK_EQ(s.r[0].y, uint16_t(0));
  CHECK(s.r.size() == 3 && isBtn(s.r[1], BTN_RIGHT) && isBtn(s.r[2], 0));
  FakeSink s2; Screen sc; sc.w = 1001; sc.h = 3;
  Executor ex2(s2, sc);
  CHECK(ex2.run(P("{\"op\":\"move\",\"x\":500,\"y\":1}", sc)).ok);
  CHECK_EQ(s2.r.size(), size_t(1));
  CHECK_EQ(s2.r[0].x, uint16_t(16384));  // 500/1000 * 32767 = 16383.5 -> 16384
  CHECK_EQ(s2.r[0].y, uint16_t(16384));
}

TEST(exec_click_without_position_uses_rel) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(!ex.hasAbs());
  CHECK(ex.run(P("{\"op\":\"click\"}")).ok);
  CHECK_EQ(s.r.size(), size_t(2));
  if (s.r.size() == 2) {
    CHECK(s.r[0].type == R::Rel); CHECK_EQ(s.r[0].buttons, uint8_t(BTN_LEFT));
    CHECK_EQ(s.r[0].dx, int8_t(0)); CHECK_EQ(s.r[0].dy, int8_t(0)); CHECK_EQ(s.r[0].wheel, int8_t(0));
    CHECK(s.r[1].type == R::Rel); CHECK_EQ(s.r[1].buttons, uint8_t(0));
  }
}

TEST(exec_click_after_move_uses_abs_position) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"steps\":[{\"op\":\"move\",\"x\":10,\"y\":20,\"space\":\"hid\"},{\"op\":\"click\"}]}")).ok);
  CHECK_EQ(s.r.size(), size_t(3));
  if (s.r.size() == 3) {
    CHECK(isAbs(s.r[0], 10, 20));
    CHECK(isBtn(s.r[1], BTN_LEFT));  // known position still clicks on the Rel device
    CHECK(isBtn(s.r[2], 0));
  }
  CHECK(ex.hasAbs());
  CHECK_EQ(ex.absX(), uint16_t(10));
}

TEST(exec_double_click) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"op\":\"click\",\"x\":100,\"y\":100,\"space\":\"hid\",\"count\":2}")).ok);
  CHECK_EQ(s.r.size(), size_t(5));
  if (s.r.size() == 5) {
    CHECK(isAbs(s.r[0], 100, 100));
    const uint8_t want[4] = {BTN_LEFT, 0, BTN_LEFT, 0};
    for (int i = 0; i < 4; i++) CHECK(isBtn(s.r[i + 1], want[i]));
    CHECK(s.of(R::Abs).size() == 1);  // no re-positioning between the clicks
    Timing t;
    CHECK(s.r[3].at - s.r[2].at >= t.clickGapMs);
  } else dump(s);
  FakeSink s3; Executor ex3(s3, Screen());
  CHECK(ex3.run(P("{\"op\":\"click\",\"count\":3}")).ok);
  CHECK_EQ(s3.r.size(), size_t(6));
}

TEST(exec_moverel_chunks) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"op\":\"moverel\",\"dx\":300,\"dy\":-10}")).ok);
  std::vector<Report> rel = s.of(R::Rel);
  CHECK_EQ(rel.size(), s.r.size());
  int sx = 0, sy = 0;
  for (auto& x : rel) {
    sx += x.dx; sy += x.dy;
    CHECK(x.dx >= -127 && x.dx <= 127);
    CHECK(x.dy >= -127 && x.dy <= 127);
    CHECK_EQ(x.wheel, int8_t(0));
    CHECK_EQ(x.buttons, uint8_t(0));
  }
  CHECK_EQ(sx, 300);
  CHECK_EQ(sy, -10);
  CHECK_EQ(rel.size(), size_t(3));  // 127 + 127 + 46
  if (rel.size() == 3) { CHECK_EQ(rel[0].dx, int8_t(127)); CHECK_EQ(rel[2].dx, int8_t(46)); }

  FakeSink s2; Executor ex2(s2, Screen());
  CHECK(ex2.run(P("{\"op\":\"moverel\",\"dx\":-10000,\"dy\":10000}")).ok);
  int tx = 0, ty = 0;
  for (auto& x : s2.r) { tx += x.dx; ty += x.dy; CHECK(x.dx >= -127); CHECK(x.dy <= 127); }
  CHECK_EQ(tx, -10000);
  CHECK_EQ(ty, 10000);
  CHECK_EQ(s2.r.size(), size_t(79));  // ceil(10000/127)
}

TEST(exec_moverel_forgets_abs) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"steps\":[{\"op\":\"move\",\"x\":10,\"y\":10},{\"op\":\"moverel\",\"dx\":5},{\"op\":\"click\"}]}")).ok);
  CHECK(!ex.hasAbs());
  CHECK(s.r.size() >= 4);
  CHECK(s.r[0].type == R::Abs);
  CHECK(s.r[1].type == R::Rel);
  CHECK_EQ(s.r[1].dx, int8_t(5));
  CHECK(s.r[s.r.size() - 2].type == R::Rel);
  CHECK_EQ(s.r[s.r.size() - 2].buttons, uint8_t(BTN_LEFT));
  CHECK(s.r.back().type == R::Rel);
  CHECK_EQ(s.r.back().buttons, uint8_t(0));
}

TEST(exec_scroll_one_notch_per_report) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"op\":\"scroll\",\"dy\":-3}")).ok);
  CHECK_EQ(s.r.size(), size_t(3));
  for (auto& x : s.r) {
    CHECK(x.type == R::Rel); CHECK_EQ(x.wheel, int8_t(-1));
    CHECK_EQ(x.dx, int8_t(0)); CHECK_EQ(x.dy, int8_t(0));
  }

  FakeSink s2; Executor ex2(s2, Screen());
  CHECK(ex2.run(P("{\"op\":\"scroll\",\"dy\":200}")).ok);
  int sum = 0;
  for (auto& x : s2.r) { CHECK_EQ(x.wheel, int8_t(1)); sum += x.wheel; }
  CHECK_EQ(sum, 200);
}

TEST(exec_scroll_gap_between_notches) {
  FakeSink s; Timing t; t.scrollGapMs = 33;
  Executor ex(s, Screen(), t);
  CHECK(ex.run(P("{\"op\":\"scroll\",\"dy\":4}")).ok);
  CHECK_EQ(s.now, uint32_t(3 * 33));  // between notches, not after the last
}

TEST(exec_scroll_invert) {
  FakeSink s; Host h; h.invertScroll = true;
  Executor ex(s, Screen(), Timing(), h);
  CHECK(ex.run(P("{\"op\":\"scroll\",\"dy\":2}")).ok);
  CHECK_EQ(s.r.size(), size_t(2));
  for (auto& x : s.r) CHECK_EQ(x.wheel, int8_t(-1));
  FakeSink s2; Executor ex2(s2, Screen(), Timing(), h);
  CHECK(ex2.run(P("{\"op\":\"scroll\",\"dy\":-1}")).ok);
  CHECK_EQ(s2.r[0].wheel, int8_t(1));
}

TEST(exec_drag_across_runs) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"op\":\"down\",\"x\":100,\"y\":100,\"space\":\"hid\"}")).ok);
  CHECK_EQ(s.r.size(), size_t(2));
  if (s.r.size() == 2) { CHECK(isAbs(s.r[0], 100, 100)); CHECK(isBtn(s.r[1], BTN_LEFT)); }
  size_t mark = s.r.size();
  CHECK(ex.run(P("{\"op\":\"move\",\"x\":900,\"y\":800,\"space\":\"hid\"}")).ok);
  CHECK_EQ(s.r.size(), mark + 1);  // run end did not release the button
  CHECK(isAbs(s.r.back(), 900, 800));
  CHECK(s.lastMouse() && s.lastMouse()->buttons == BTN_LEFT);  // held state unchanged
  CHECK(ex.run(P("{\"op\":\"moverel\",\"dx\":3}")).ok);
  CHECK_EQ(s.r.back().buttons, uint8_t(BTN_LEFT));
  CHECK(ex.run(P("{\"op\":\"up\",\"x\":50,\"y\":60,\"space\":\"hid\"}")).ok);
  CHECK(s.r.size() >= 2);
  CHECK(isAbs(s.r[s.r.size() - 2], 50, 60));
  CHECK(isBtn(s.r.back(), 0));
  for (auto& x : s.of(R::Kbd)) CHECK(allUp(x));
}

TEST(exec_down_up_multiple_buttons) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"steps\":[{\"op\":\"down\",\"button\":\"left\"},{\"op\":\"down\",\"button\":\"right\"},{\"op\":\"up\",\"button\":\"left\"}]}")).ok);
  CHECK_EQ(s.r.size(), size_t(3));
  CHECK_EQ(s.r[0].buttons, uint8_t(BTN_LEFT));
  CHECK_EQ(s.r[1].buttons, uint8_t(BTN_LEFT | BTN_RIGHT));
  CHECK_EQ(s.r[2].buttons, uint8_t(BTN_RIGHT));
}

TEST(exec_release_op) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"op\":\"down\",\"button\":\"middle\"}")).ok);
  RunResult rr = ex.run(P("{\"op\":\"release\"}"));
  CHECK(rr.ok);
  CHECK_EQ(rr.done, size_t(1));
  CHECK(s.lastKbd() && allUp(*s.lastKbd()));
  CHECK(s.lastMouse() && s.lastMouse()->buttons == 0);
}

TEST(exec_release_all_direct) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"op\":\"down\",\"x\":1,\"y\":2,\"space\":\"hid\"}")).ok);
  ex.releaseAll();
  CHECK(s.lastKbd() && allUp(*s.lastKbd()));
  CHECK(isBtn(s.r.back(), 0));  // release goes to the Rel device even with a known position
  CHECK(ex.hasAbs());
  CHECK_EQ(ex.absX(), uint16_t(1));
  CHECK_EQ(ex.absY(), uint16_t(2));
}

TEST(exec_wait_virtual_time) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"op\":\"wait\",\"ms\":250}")).ok);
  CHECK_EQ(s.now, uint32_t(250));
  CHECK(s.r.empty());
  FakeSink s0; Executor ex0(s0, Screen());
  CHECK(ex0.run(P("{\"op\":\"wait\",\"ms\":0}")).ok);
  CHECK_EQ(s0.now, uint32_t(0));
}

// ---------- cancellation ----------

TEST(exec_cancel_mid_typing) {
  FakeSink s; s.cancelAfter = 3;  // after "h" down/up and "e" down
  Executor ex(s, Screen());
  RunResult rr = ex.run(P("{\"op\":\"type\",\"text\":\"hello\"}"));
  CHECK(!rr.ok);
  CHECK(rr.err.find("paused") != std::string::npos);
  CHECK_EQ(rr.done, size_t(0));
  CHECK(s.lastKbd() && allUp(*s.lastKbd()));
  CHECK(s.lastMouse() && s.lastMouse()->buttons == 0);
  // no more characters were typed after the cancel
  int downs = 0;
  for (auto& x : s.r) if (x.type == R::Kbd && x.keys[0]) downs++;
  CHECK_EQ(downs, 2);
}

TEST(exec_cancel_mid_shifted_char) {
  FakeSink s; s.cancelAfter = 2;  // shift alone, shift+A, then cancel while held
  Executor ex(s, Screen());
  RunResult rr = ex.run(P("{\"op\":\"type\",\"text\":\"AB\"}"));
  CHECK(!rr.ok);
  CHECK(rr.err.find("paused") != std::string::npos);
  CHECK(s.lastKbd() && allUp(*s.lastKbd()));
}

TEST(exec_cancel_mid_click_releases_button) {
  FakeSink s; s.cancelAfter = 2;  // move, press -> cancel during hold
  Executor ex(s, Screen());
  RunResult rr = ex.run(P("{\"op\":\"click\",\"x\":10,\"y\":10,\"space\":\"hid\"}"));
  CHECK(!rr.ok);
  CHECK(rr.err.find("paused") != std::string::npos);
  CHECK(s.lastMouse() && s.lastMouse()->buttons == 0);
  CHECK(s.lastKbd() && allUp(*s.lastKbd()));
}

TEST(exec_cancel_mid_combo_releases_mods) {
  FakeSink s; s.cancelAfter = 2;  // mods-only, mods+keys -> cancel during hold
  Executor ex(s, Screen());
  RunResult rr = ex.run(P("{\"op\":\"key\",\"keys\":\"ctrl+alt+delete\"}"));
  CHECK(!rr.ok);
  CHECK(rr.err.find("paused") != std::string::npos);
  CHECK(s.lastKbd() && allUp(*s.lastKbd()));
  CHECK(s.lastMouse() && s.lastMouse()->buttons == 0);
}

TEST(exec_cancel_releases_held_drag) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"op\":\"down\",\"button\":\"left\"}")).ok);
  s.cancelAtMs = 100;
  RunResult rr = ex.run(P("{\"steps\":[{\"op\":\"moverel\",\"dx\":5},{\"op\":\"wait\",\"ms\":1000},{\"op\":\"up\"}]}"));
  CHECK(!rr.ok);
  CHECK(rr.err.find("paused") != std::string::npos);
  CHECK_EQ(rr.done, size_t(1));
  CHECK(s.now < 1000);  // the wait was cut short
  CHECK(s.lastMouse() && s.lastMouse()->buttons == 0);
  CHECK(s.lastKbd() && allUp(*s.lastKbd()));
}

TEST(exec_cancel_before_start) {
  FakeSink s; s.cancelFlag = true;
  Executor ex(s, Screen());
  RunResult rr = ex.run(P("{\"op\":\"type\",\"text\":\"x\"}"));
  CHECK(!rr.ok);
  CHECK(rr.err.find("paused") != std::string::npos);
  CHECK_EQ(rr.done, size_t(0));
  for (auto& x : s.r) CHECK(x.type != R::Kbd || allUp(x));
}

TEST(exec_cancel_between_steps_done_count) {
  FakeSink s; s.cancelAtMs = 10;
  Executor ex(s, Screen());
  RunResult rr = ex.run(P("{\"steps\":[{\"op\":\"release\"},{\"op\":\"wait\",\"ms\":10},{\"op\":\"click\"},{\"op\":\"click\"}]}"));
  CHECK(!rr.ok);
  CHECK(rr.err.find("paused") != std::string::npos);
  CHECK(rr.done <= size_t(2));
  // no click was sent after the pause
  for (auto& x : s.r) CHECK(x.buttons == 0);
}

// ---------- sink failure ----------

TEST(exec_usb_not_ready_keyboard) {
  FakeSink s; s.failKbd = true;
  Executor ex(s, Screen());
  RunResult rr = ex.run(P("{\"steps\":[{\"op\":\"wait\",\"ms\":1},{\"op\":\"type\",\"text\":\"a\"}]}"));
  CHECK(!rr.ok);
  CHECK(rr.err.find("output not ready") != std::string::npos);
  CHECK(rr.err.find("step 1") != std::string::npos);
  CHECK_EQ(rr.done, size_t(1));
  FakeSink s2; s2.failKbd = true;
  Executor ex2(s2, Screen());
  rr = ex2.run(P("{\"op\":\"key\",\"keys\":\"ctrl+c\"}"));
  CHECK(!rr.ok);
  CHECK(rr.err.find("output not ready") != std::string::npos);
}

TEST(exec_usb_not_ready_mouse) {
  FakeSink s; s.failAbs = true;
  Executor ex(s, Screen());
  RunResult rr = ex.run(P("{\"op\":\"click\",\"x\":1,\"y\":1}"));
  CHECK(!rr.ok);
  CHECK(rr.err.find("output not ready") != std::string::npos);
  FakeSink s4; s4.failRel = true;  // position works, button press does not
  Executor ex4(s4, Screen());
  rr = ex4.run(P("{\"op\":\"click\",\"x\":1,\"y\":1}"));
  CHECK(!rr.ok);
  CHECK(rr.err.find("output not ready") != std::string::npos);
  FakeSink s2; s2.failRel = true;
  Executor ex2(s2, Screen());
  rr = ex2.run(P("{\"op\":\"scroll\",\"dy\":2}"));
  CHECK(!rr.ok);
  CHECK(rr.err.find("output not ready") != std::string::npos);
  FakeSink s3; s3.failRel = true;
  Executor ex3(s3, Screen());
  rr = ex3.run(P("{\"op\":\"moverel\",\"dx\":2}"));
  CHECK(!rr.ok);
  CHECK(rr.err.find("output not ready") != std::string::npos);
}

// ---------- done count ----------

TEST(exec_done_counts) {
  FakeSink s; Executor ex(s, Screen());
  RunResult rr = ex.run(P("{\"steps\":[{\"op\":\"type\",\"text\":\"x\"},{\"op\":\"key\",\"keys\":\"enter\"},{\"op\":\"click\"},{\"op\":\"wait\",\"ms\":1}]}"));
  CHECK(rr.ok);
  CHECK_EQ(rr.done, size_t(4));
  CHECK(rr.err.empty());
  std::vector<Action> none;
  RunResult r0 = ex.run(none);
  CHECK(r0.ok);
  CHECK_EQ(r0.done, size_t(0));
}

TEST(exec_failure_releases_everything) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"op\":\"down\",\"button\":\"right\"}")).ok);
  s.failKbd = true;
  RunResult rr = ex.run(P("{\"op\":\"type\",\"text\":\"z\"}"));
  CHECK(!rr.ok);
  CHECK(s.lastMouse() && s.lastMouse()->buttons == 0);
  CHECK(s.lastKbd() && allUp(*s.lastKbd()));
}

TEST(exec_scroll_and_moverel_keep_held_buttons) {
  // Rel reports own the button state, so every Rel report during a drag must carry it.
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"steps\":[{\"op\":\"down\",\"x\":10,\"y\":10,\"space\":\"hid\"},{\"op\":\"scroll\",\"dy\":2},{\"op\":\"moverel\",\"dx\":-300}]}")).ok);
  size_t rel = 0;
  for (auto& x : s.r) if (x.type == R::Rel) { rel++; CHECK_EQ(x.buttons, uint8_t(BTN_LEFT)); }
  CHECK_EQ(rel, size_t(1 + 2 + 3));  // press + 2 wheel notches + 3 motion chunks
  CHECK(!ex.hasAbs());
}

TEST(exec_key_hold_ms) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"op\":\"key\",\"keys\":\"capslock\",\"hold_ms\":250}")).ok);
  auto kb = s.of(R::Kbd);
  CHECK_EQ(kb.size(), size_t(2));             // down, up
  CHECK_EQ(kb[1].at - kb[0].at, uint32_t(250));
  FakeSink s2; Executor ex2(s2, Screen());
  CHECK(ex2.run(P("{\"op\":\"key\",\"keys\":\"a\"}")).ok);
  auto kb2 = s2.of(R::Kbd);
  CHECK_EQ(kb2[1].at - kb2[0].at, uint32_t(Timing().comboHoldMs));
}

TEST(exec_capslock_default_hold) {
  FakeSink s; Executor ex(s, Screen());
  CHECK(ex.run(P("{\"op\":\"key\",\"keys\":\"capslock\"}")).ok);
  auto kb = s.of(R::Kbd);
  CHECK_EQ(kb[1].at - kb[0].at, uint32_t(Timing().capsHoldMs));
  FakeSink s2; Executor ex2(s2, Screen());   // an explicit hold still wins
  CHECK(ex2.run(P("{\"op\":\"key\",\"keys\":\"capslock\",\"hold_ms\":30}")).ok);
  auto kb2 = s2.of(R::Kbd);
  CHECK_EQ(kb2[1].at - kb2[0].at, uint32_t(30));
}
