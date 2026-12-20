// actions.h: parseRequest validation, pxToHid scaling, summarize masking.
#include "minitest.h"
#include "actions.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
using namespace hk;

namespace {

bool parse(const std::string& j, std::vector<Action>& v, std::string& err, Screen s = Screen()) {
  err.clear();
  v.push_back(Action());  // must be cleared by parseRequest
  return parseRequest(j.c_str(), j.size(), s, v, err);
}

// Parse must fail, leave `out` empty and produce an error containing `needle`.
bool fails(const std::string& j, const char* needle = "", Screen s = Screen()) {
  std::vector<Action> v; std::string err;
  bool ok = parse(j, v, err, s);
  bool good = !ok && v.empty() && !err.empty() && err.find(needle) != std::string::npos;
  if (!good) std::printf("  json %s -> ok=%d n=%zu err='%s' (want '%s')\n", j.c_str(), ok, v.size(), err.c_str(), needle);
  return good;
}

// Parse must succeed with exactly one action.
bool one(const std::string& j, Action& a, Screen s = Screen()) {
  std::vector<Action> v; std::string err;
  bool ok = parse(j, v, err, s);
  if (!ok || v.size() != 1) { std::printf("  json %s -> ok=%d n=%zu err='%s'\n", j.c_str(), ok, v.size(), err.c_str()); return false; }
  a = v[0];
  return true;
}

std::string steps(const std::vector<std::string>& s) {
  std::string j = "{\"steps\":[";
  for (size_t i = 0; i < s.size(); i++) { if (i) j += ","; j += s[i]; }
  return j + "]}";
}

bool startsWith(const std::string& s, const std::string& p) { return s.compare(0, p.size(), p) == 0; }

}  // namespace

// ---------- shape ----------

TEST(act_single_step_and_steps) {
  Action a;
  CHECK(one("{\"op\":\"release\"}", a));
  CHECK(a.op == Op::Release);
  std::vector<Action> v; std::string err;
  CHECK(parse(steps({"{\"op\":\"type\",\"text\":\"Hi\"}", "{\"op\":\"click\",\"x\":10,\"y\":20}",
                     "{\"op\":\"wait\",\"ms\":5}"}), v, err));
  CHECK_EQ(v.size(), size_t(3));
  CHECK(v[0].op == Op::Text);
  CHECK(v[1].op == Op::Click);
  CHECK(v[2].op == Op::Wait);
  CHECK_EQ(v[0].text, std::string("Hi"));
}

TEST(act_shape_errors) {
  CHECK(fails("not json"));
  CHECK(fails("{\"op\":\"type\""));
  CHECK(fails(""));
  CHECK(fails("[]"));
  CHECK(fails("[{\"op\":\"release\"}]"));
  CHECK(fails("42"));
  CHECK(fails("\"release\""));
  CHECK(fails("null"));
  CHECK(fails("{}"));                          // missing op
  CHECK(fails("{\"op\":5}"));
  CHECK(fails("{\"steps\":[]}"));
  CHECK(fails("{\"steps\":{}}"));
  CHECK(fails("{\"steps\":\"release\"}"));
  CHECK(fails("{\"steps\":5}"));
  CHECK(fails(steps({"5"}), "step 0: "));
  CHECK(fails(steps({"{\"op\":\"release\"}", "[]"}), "step 1: "));
  CHECK(fails(steps({"{\"op\":\"release\"}", "\"x\""}), "step 1: "));
  CHECK(fails(steps({"{}"}), "step 0: "));
}

TEST(act_unknown_op) {
  CHECK(fails("{\"op\":\"jump\"}", "jump"));
  CHECK(fails("{\"op\":\"TYPE\",\"text\":\"a\"}"));
  CHECK(fails("{\"op\":\"\"}"));
}

TEST(act_step_index_prefix) {
  std::vector<Action> v; std::string err;
  CHECK(!parse(steps({"{\"op\":\"release\"}", "{\"op\":\"release\"}", "{\"op\":\"bogus\"}"}), v, err));
  CHECK(startsWith(err, "step 2: "));
  CHECK(v.empty());
  CHECK(!parse(steps({"{\"op\":\"wait\"}"}), v, err));
  CHECK(startsWith(err, "step 0: "));
  CHECK(v.empty());
  // later step error after earlier valid ones: out must still be empty
  CHECK(!parse(steps({"{\"op\":\"type\",\"text\":\"ok\"}", "{\"op\":\"click\",\"count\":9}"}), v, err));
  CHECK(startsWith(err, "step 1: "));
  CHECK(v.empty());
}

TEST(act_step_count_limits) {
  std::vector<std::string> s(64, "{\"op\":\"release\"}");
  std::vector<Action> v; std::string err;
  CHECK(parse(steps(s), v, err));
  CHECK_EQ(v.size(), size_t(64));
  s.push_back("{\"op\":\"release\"}");
  CHECK(fails(steps(s)));
  CHECK_EQ(MAX_STEPS, size_t(64));
}

// ---------- type ----------

TEST(act_type_ok) {
  Action a;
  CHECK(one("{\"op\":\"type\",\"text\":\"hello\\n\\tWorld!~\"}", a));
  CHECK(a.op == Op::Text);
  CHECK_EQ(a.text, std::string("hello\n\tWorld!~"));
}

TEST(act_type_errors) {
  CHECK(fails("{\"op\":\"type\"}"));
  CHECK(fails("{\"op\":\"type\",\"text\":\"\"}"));
  CHECK(fails("{\"op\":\"type\",\"text\":5}"));
  CHECK(fails("{\"op\":\"type\",\"text\":null}"));
  CHECK(fails("{\"op\":\"type\",\"text\":[\"a\"]}"));
}

TEST(act_type_unsupported_char_index) {
  // U+00E9 is UTF-8 C3 A9: first offending byte is at index 2
  CHECK(fails("{\"op\":\"type\",\"text\":\"ab\\u00e9\"}", "index 2"));
  CHECK(fails("{\"op\":\"type\",\"text\":\"\\u0001\"}", "index 0"));
  CHECK(fails("{\"op\":\"type\",\"text\":\"abc\\r\"}", "index 3"));
  CHECK(fails(steps({"{\"op\":\"release\"}", "{\"op\":\"type\",\"text\":\"x\\u007f\"}"}), "step 1: "));
  CHECK(fails("{\"op\":\"type\",\"text\":\"x\\u007f\"}", "index 1"));
}

TEST(act_type_total_limit) {
  std::string t4096(4096, 'a');
  Action a;
  CHECK(one("{\"op\":\"type\",\"text\":\"" + t4096 + "\"}", a));
  CHECK_EQ(a.text.size(), size_t(4096));
  CHECK(fails("{\"op\":\"type\",\"text\":\"" + t4096 + "a\"}"));
  std::vector<Action> v; std::string err;
  std::string half(2048, 'b');
  std::string st = "{\"op\":\"type\",\"text\":\"" + half + "\"}";
  CHECK(parse(steps({st, st}), v, err));
  CHECK_EQ(v.size(), size_t(2));
  CHECK(fails(steps({st, st, "{\"op\":\"type\",\"text\":\"c\"}"}), "step 2: "));
  CHECK_EQ(MAX_TEXT_TOTAL, size_t(4096));
}

// ---------- key ----------

TEST(act_key_ok) {
  Action a;
  CHECK(one("{\"op\":\"key\",\"keys\":\"ctrl+shift+t\"}", a));
  CHECK(a.op == Op::Key);
  CHECK_EQ(a.combo.mods, uint8_t(MOD_LCTRL | MOD_LSHIFT));
  CHECK_EQ(a.combo.nkeys, uint8_t(1));
  CHECK_EQ(a.combo.keys[0], uint8_t(0x17));
  CHECK_EQ(a.comboSrc, std::string("ctrl+shift+t"));
}

TEST(act_key_errors) {
  CHECK(fails("{\"op\":\"key\"}", "key"));
  CHECK(fails("{\"op\":\"key\",\"keys\":5}"));
  CHECK(fails("{\"op\":\"key\",\"keys\":\"\"}"));
  CHECK(fails("{\"op\":\"key\",\"keys\":\"ctrl+bogus\"}"));
  CHECK(fails("{\"op\":\"key\",\"keys\":\"ctrl+\"}"));
  CHECK(fails("{\"op\":\"key\",\"keys\":\"a+b+c+d+e+f+g\"}"));
}

// ---------- move / positions ----------

TEST(act_move_ok) {
  Action a;
  CHECK(one("{\"op\":\"move\",\"x\":100,\"y\":200}", a));
  CHECK(a.op == Op::Move);
  CHECK(a.hasPos);
  CHECK(!a.hid);
  CHECK_EQ(a.x, int32_t(100));
  CHECK_EQ(a.y, int32_t(200));
  CHECK(one("{\"op\":\"move\",\"x\":0,\"y\":0}", a));
  CHECK(one("{\"op\":\"move\",\"x\":1919,\"y\":1079}", a));
  CHECK_EQ(a.x, int32_t(1919));
  CHECK(one("{\"op\":\"move\",\"x\":100,\"y\":200,\"space\":\"px\"}", a));
  CHECK(!a.hid);
}

TEST(act_move_errors) {
  CHECK(fails("{\"op\":\"move\"}"));
  CHECK(fails("{\"op\":\"move\",\"x\":5}"));
  CHECK(fails("{\"op\":\"move\",\"y\":5}"));
  CHECK(fails("{\"op\":\"move\",\"x\":1920,\"y\":0}"));
  CHECK(fails("{\"op\":\"move\",\"x\":0,\"y\":1080}"));
  CHECK(fails("{\"op\":\"move\",\"x\":-1,\"y\":0}"));
  CHECK(fails("{\"op\":\"move\",\"x\":0,\"y\":-1}"));
  CHECK(fails("{\"op\":\"move\",\"x\":1.5,\"y\":2}"));
  CHECK(fails("{\"op\":\"move\",\"x\":1.0,\"y\":2}"));
  CHECK(fails("{\"op\":\"move\",\"x\":\"1\",\"y\":2}"));
  CHECK(fails("{\"op\":\"move\",\"x\":true,\"y\":2}"));
  CHECK(fails("{\"op\":\"move\",\"x\":[1],\"y\":2}"));
  CHECK(fails("{\"op\":\"move\",\"x\":99999999999,\"y\":2}"));
}

TEST(act_custom_screen_bounds) {
  Screen s; s.w = 800; s.h = 600;
  Action a;
  CHECK(one("{\"op\":\"move\",\"x\":799,\"y\":599}", a, s));
  CHECK(fails("{\"op\":\"move\",\"x\":800,\"y\":0}", "", s));
  CHECK(fails("{\"op\":\"move\",\"x\":0,\"y\":600}", "", s));
}

TEST(act_space_hid) {
  Action a;
  CHECK(one("{\"op\":\"move\",\"x\":0,\"y\":32767,\"space\":\"hid\"}", a));
  CHECK(a.hid);
  CHECK(a.hasPos);
  CHECK_EQ(a.x, int32_t(0));
  CHECK_EQ(a.y, int32_t(32767));
  // hid coordinates are not bounded by the pixel screen
  CHECK(one("{\"op\":\"click\",\"x\":5000,\"y\":5000,\"space\":\"hid\"}", a));
  CHECK(a.hid);
  CHECK(fails("{\"op\":\"move\",\"x\":32768,\"y\":0,\"space\":\"hid\"}"));
  CHECK(fails("{\"op\":\"move\",\"x\":0,\"y\":32768,\"space\":\"hid\"}"));
  CHECK(fails("{\"op\":\"move\",\"x\":-1,\"y\":0,\"space\":\"hid\"}"));
  CHECK(fails("{\"op\":\"move\",\"x\":0.5,\"y\":0,\"space\":\"hid\"}"));
}

TEST(act_space_bad_value) {
  CHECK(fails("{\"op\":\"move\",\"x\":1,\"y\":1,\"space\":\"screen\"}", "space"));
  CHECK(fails("{\"op\":\"move\",\"x\":1,\"y\":1,\"space\":\"HID\"}"));
  CHECK(fails("{\"op\":\"move\",\"x\":1,\"y\":1,\"space\":\"\"}"));
}

TEST(act_space_wrong_type) {
  // A non-string space is a malformed request, not an implicit "px".
  CHECK(fails("{\"op\":\"move\",\"x\":1,\"y\":1,\"space\":5}"));
  CHECK(fails("{\"op\":\"move\",\"x\":1,\"y\":1,\"space\":true}"));
}

// ---------- moverel ----------

TEST(act_moverel) {
  Action a;
  CHECK(one("{\"op\":\"moverel\",\"dx\":-40,\"dy\":10}", a));
  CHECK(a.op == Op::MoveRel);
  CHECK_EQ(a.dx, int32_t(-40));
  CHECK_EQ(a.dy, int32_t(10));
  CHECK(one("{\"op\":\"moverel\",\"dx\":5}", a));
  CHECK_EQ(a.dx, int32_t(5)); CHECK_EQ(a.dy, int32_t(0));
  CHECK(one("{\"op\":\"moverel\",\"dy\":-7}", a));
  CHECK_EQ(a.dx, int32_t(0)); CHECK_EQ(a.dy, int32_t(-7));
  CHECK(one("{\"op\":\"moverel\",\"dx\":10000,\"dy\":-10000}", a));
  CHECK(fails("{\"op\":\"moverel\"}"));
  CHECK(fails("{\"op\":\"moverel\",\"dx\":10001}"));
  CHECK(fails("{\"op\":\"moverel\",\"dy\":-10001}"));
  CHECK(fails("{\"op\":\"moverel\",\"dx\":1.5}"));
  CHECK(fails("{\"op\":\"moverel\",\"dx\":\"3\"}"));
}

// ---------- click / down / up ----------

TEST(act_click) {
  Action a;
  CHECK(one("{\"op\":\"click\"}", a));
  CHECK(a.op == Op::Click);
  CHECK(!a.hasPos);
  CHECK_EQ(a.button, uint8_t(BTN_LEFT));
  CHECK_EQ(a.count, uint8_t(1));
  CHECK(one("{\"op\":\"click\",\"x\":100,\"y\":200,\"button\":\"right\",\"count\":2}", a));
  CHECK(a.hasPos);
  CHECK_EQ(a.x, int32_t(100)); CHECK_EQ(a.y, int32_t(200));
  CHECK_EQ(a.button, uint8_t(BTN_RIGHT));
  CHECK_EQ(a.count, uint8_t(2));
  CHECK(one("{\"op\":\"click\",\"count\":3}", a));
  CHECK_EQ(a.count, uint8_t(3));
  CHECK(one("{\"op\":\"click\",\"button\":\"middle\"}", a)); CHECK_EQ(a.button, uint8_t(BTN_MIDDLE));
  CHECK(one("{\"op\":\"click\",\"button\":\"back\"}", a)); CHECK_EQ(a.button, uint8_t(BTN_BACK));
  CHECK(one("{\"op\":\"click\",\"button\":\"forward\"}", a)); CHECK_EQ(a.button, uint8_t(BTN_FORWARD));
  CHECK(one("{\"op\":\"click\",\"button\":\"left\"}", a)); CHECK_EQ(a.button, uint8_t(BTN_LEFT));
}

TEST(act_click_errors) {
  CHECK(fails("{\"op\":\"click\",\"count\":0}", "count"));
  CHECK(fails("{\"op\":\"click\",\"count\":4}", "count"));
  CHECK(fails("{\"op\":\"click\",\"count\":-1}"));
  CHECK(fails("{\"op\":\"click\",\"count\":2.0}"));
  CHECK(fails("{\"op\":\"click\",\"count\":\"2\"}"));
  CHECK(fails("{\"op\":\"click\",\"button\":\"bogus\"}", "button"));
  CHECK(fails("{\"op\":\"click\",\"button\":\"Left\"}"));
  CHECK(fails("{\"op\":\"click\",\"x\":10}"));
  CHECK(fails("{\"op\":\"click\",\"y\":10}"));
  CHECK(fails("{\"op\":\"click\",\"x\":5000,\"y\":10}"));
}

TEST(act_button_wrong_type) {
  // A non-string button must be rejected, not silently treated as "left".
  CHECK(fails("{\"op\":\"click\",\"button\":2}"));
  CHECK(fails("{\"op\":\"down\",\"button\":true}"));
}

TEST(act_down_up) {
  Action a;
  CHECK(one("{\"op\":\"down\",\"button\":\"left\"}", a));
  CHECK(a.op == Op::Down);
  CHECK(!a.hasPos);
  CHECK(one("{\"op\":\"up\",\"button\":\"right\",\"x\":3,\"y\":4}", a));
  CHECK(a.op == Op::Up);
  CHECK_EQ(a.button, uint8_t(BTN_RIGHT));
  CHECK(a.hasPos);
  CHECK(one("{\"op\":\"down\"}", a));
  CHECK_EQ(a.button, uint8_t(BTN_LEFT));
  CHECK(fails("{\"op\":\"down\",\"button\":\"nope\"}"));
  CHECK(fails("{\"op\":\"up\",\"x\":1}"));
  CHECK(fails("{\"op\":\"down\",\"x\":-1,\"y\":1}"));
}

// ---------- scroll ----------

TEST(act_scroll) {
  Action a;
  CHECK(one("{\"op\":\"scroll\",\"dy\":-3}", a));
  CHECK(a.op == Op::Scroll);
  CHECK_EQ(a.dy, int32_t(-3));
  CHECK(one("{\"op\":\"scroll\",\"dy\":200}", a));
  CHECK(one("{\"op\":\"scroll\",\"dy\":-200}", a));
  CHECK(fails("{\"op\":\"scroll\",\"dy\":0}"));
  CHECK(fails("{\"op\":\"scroll\"}"));
  CHECK(fails("{\"op\":\"scroll\",\"dx\":3}"));
  CHECK(fails("{\"op\":\"scroll\",\"dy\":201}"));
  CHECK(fails("{\"op\":\"scroll\",\"dy\":-201}"));
  CHECK(fails("{\"op\":\"scroll\",\"dy\":1.5}"));
  CHECK(fails("{\"op\":\"scroll\",\"dy\":\"2\"}"));
}

// ---------- wait ----------

TEST(act_wait) {
  Action a;
  CHECK(one("{\"op\":\"wait\",\"ms\":250}", a));
  CHECK(a.op == Op::Wait);
  CHECK_EQ(a.ms, uint32_t(250));
  CHECK(one("{\"op\":\"wait\",\"ms\":0}", a));
  CHECK(one("{\"op\":\"wait\",\"ms\":10000}", a));
  CHECK_EQ(a.ms, uint32_t(10000));
  CHECK(fails("{\"op\":\"wait\",\"ms\":10001}"));
  CHECK(fails("{\"op\":\"wait\",\"ms\":-1}"));
  CHECK(fails("{\"op\":\"wait\"}"));
  CHECK(fails("{\"op\":\"wait\",\"ms\":2.5}"));
  CHECK(fails("{\"op\":\"wait\",\"ms\":\"100\"}"));
}

TEST(act_wait_total) {
  std::string w = "{\"op\":\"wait\",\"ms\":10000}";
  std::vector<Action> v; std::string err;
  CHECK(parse(steps({w, w, w}), v, err));  // exactly 30000
  CHECK_EQ(v.size(), size_t(3));
  CHECK(fails(steps({w, w, w, "{\"op\":\"wait\",\"ms\":1}"}), "step 3: "));
  CHECK(fails(steps({w, w, "{\"op\":\"wait\",\"ms\":9999}", "{\"op\":\"wait\",\"ms\":2}"}), "step 3: "));
  CHECK_EQ(MAX_WAIT_MS, uint32_t(10000));
  CHECK_EQ(MAX_WAIT_TOTAL_MS, uint32_t(30000));
}

// ---------- pxToHid ----------

TEST(act_px_to_hid_endpoints) {
  CHECK_EQ(pxToHid(0, 1920), uint16_t(0));
  CHECK_EQ(pxToHid(1919, 1920), uint16_t(32767));
  CHECK_EQ(pxToHid(0, 1080), uint16_t(0));
  CHECK_EQ(pxToHid(1079, 1080), uint16_t(32767));
  CHECK_EQ(pxToHid(1, 2), uint16_t(32767));
  CHECK_EQ(pxToHid(0, 2), uint16_t(0));
}

TEST(act_px_to_hid_clamp) {
  CHECK_EQ(pxToHid(-1, 1920), uint16_t(0));
  CHECK_EQ(pxToHid(-100000, 1920), uint16_t(0));
  CHECK_EQ(pxToHid(1920, 1920), uint16_t(32767));
  CHECK_EQ(pxToHid(100000, 1920), uint16_t(32767));
}

TEST(act_px_to_hid_degenerate_extent) {
  CHECK_EQ(pxToHid(0, 1), uint16_t(0));
  CHECK_EQ(pxToHid(5, 1), uint16_t(0));
  CHECK_EQ(pxToHid(0, 0), uint16_t(0));
  CHECK_EQ(pxToHid(10, -5), uint16_t(0));
}

TEST(act_px_to_hid_rounding_monotonic) {
  const int32_t exts[] = {2, 3, 7, 640, 1080, 1920, 2560, 3840, 7680};
  for (int32_t e : exts) {
    uint16_t prev = 0;
    int bad = 0;
    for (int32_t px = 0; px < e; px++) {
      long want = std::lround(double(px) * 32767.0 / double(e - 1));
      uint16_t got = pxToHid(px, e);
      if (long(got) != want || got < prev) bad++;
      prev = got;
    }
    if (bad) std::printf("  extent %ld: %d mismatches\n", long(e), bad);
    CHECK_EQ(bad, 0);
  }
  CHECK_EQ(pxToHid(960, 1920), uint16_t(16392));  // 960*32767/1919 = 16392.04
}

TEST(act_px_to_hid_large_extent) {
  // The contract holds for any extent, including very large ones.
  CHECK_EQ(pxToHid(199999, 200000), uint16_t(32767));
  CHECK_EQ(pxToHid(100000, 200001), uint16_t(16384));  // 100000*32767/200000 = 16383.5 -> 16384
}

// ---------- summarize ----------

TEST(act_summarize_masks_text) {
  Action a;
  CHECK(one("{\"op\":\"type\",\"text\":\"hunter2secret\"}", a));
  std::string s = summarize(a);
  CHECK(s.find("hunter2") == std::string::npos);
  CHECK(s.find("secret") == std::string::npos);
  CHECK(s.find("type") != std::string::npos);
  CHECK(s.find("13") != std::string::npos);  // length is fine to show
  CHECK(s.find('\n') == std::string::npos);
  // Long text: still masked and short
  std::string big(4000, 'Q');
  CHECK(one("{\"op\":\"type\",\"text\":\"" + big + "\"}", a));
  s = summarize(a);
  CHECK(s.find("QQ") == std::string::npos);
  CHECK(s.size() < 64);
  // newline inside text must not break the one-line summary
  CHECK(one("{\"op\":\"type\",\"text\":\"pass\\nword\"}", a));
  s = summarize(a);
  CHECK(s.find('\n') == std::string::npos);
  CHECK(s.find("pass") == std::string::npos);
}

TEST(act_summarize_readable) {
  struct { const char* json; std::vector<const char*> parts; } T[] = {
    {"{\"op\":\"key\",\"keys\":\"ctrl+c\"}", {"key", "ctrl+c"}},
    {"{\"op\":\"move\",\"x\":100,\"y\":200}", {"move", "100", "200"}},
    {"{\"op\":\"move\",\"x\":7,\"y\":9,\"space\":\"hid\"}", {"move", "7", "9", "hid"}},
    {"{\"op\":\"moverel\",\"dx\":-40,\"dy\":10}", {"moverel", "-40", "10"}},
    {"{\"op\":\"click\",\"x\":10,\"y\":20,\"button\":\"right\",\"count\":2}", {"click", "right", "10", "20", "2"}},
    {"{\"op\":\"click\"}", {"click", "left"}},
    {"{\"op\":\"down\",\"button\":\"middle\"}", {"down", "middle"}},
    {"{\"op\":\"up\",\"button\":\"left\"}", {"up", "left"}},
    {"{\"op\":\"scroll\",\"dy\":-3}", {"scroll", "-3"}},
    {"{\"op\":\"wait\",\"ms\":250}", {"wait", "250"}},
    {"{\"op\":\"release\"}", {"release"}},
  };
  for (auto& t : T) {
    Action a;
    CHECK(one(t.json, a));
    std::string s = summarize(a);
    CHECK(s.find('\n') == std::string::npos);
    for (const char* p : t.parts) {
      if (s.find(p) == std::string::npos) std::printf("  summary '%s' lacks '%s'\n", s.c_str(), p);
      CHECK(s.find(p) != std::string::npos);
    }
  }
}

TEST(act_key_hold_ms) {
  Action a;
  CHECK(one("{\"op\":\"key\",\"keys\":\"capslock\",\"hold_ms\":200}", a));
  CHECK_EQ(a.ms, uint32_t(200));
  CHECK(one("{\"op\":\"key\",\"keys\":\"a\"}", a));
  CHECK_EQ(a.ms, uint32_t(0));
  CHECK(fails("{\"op\":\"key\",\"keys\":\"a\",\"hold_ms\":0}"));
  CHECK(fails("{\"op\":\"key\",\"keys\":\"a\",\"hold_ms\":10001}"));
  CHECK(fails("{\"op\":\"key\",\"keys\":\"a\",\"hold_ms\":\"200\"}"));
  // holds count against the 30 s budget
  CHECK(fails("{\"steps\":[{\"op\":\"key\",\"keys\":\"a\",\"hold_ms\":10000},{\"op\":\"wait\",\"ms\":10000},{\"op\":\"key\",\"keys\":\"a\",\"hold_ms\":10000},{\"op\":\"wait\",\"ms\":1}]}"));
}
