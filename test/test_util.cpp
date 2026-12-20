// util.h: token compare, bearer header, rate limit, activity ring, copyStr.
#include "minitest.h"
#include "util.h"
#include <cstring>
#include <string>
using namespace hk;

// ---------- tokenEquals ----------

TEST(util_token_equal) {
  CHECK(tokenEquals("s3cret", "s3cret"));
  CHECK(tokenEquals("a", "a"));
  std::string longTok(200, 'k');
  CHECK(tokenEquals(longTok.c_str(), longTok.c_str()));
}

TEST(util_token_different) {
  CHECK(!tokenEquals("s3cret", "s3creT"));
  CHECK(!tokenEquals("s3cret", "x3cret"));
  CHECK(!tokenEquals("abc", "abd"));
}

TEST(util_token_prefix_and_longer) {
  CHECK(!tokenEquals("s3cret", "s3cre"));    // given is a prefix
  CHECK(!tokenEquals("s3cret", "s"));
  CHECK(!tokenEquals("s3cret", "s3cret!"));  // given is longer
  CHECK(!tokenEquals("s3cret", "s3cretXXXXXXXXXXXXXXXX"));
  CHECK(!tokenEquals("s3cret", ""));
}

TEST(util_token_empty_and_null) {
  CHECK(!tokenEquals("", ""));
  CHECK(!tokenEquals("", "anything"));
  CHECK(!tokenEquals(nullptr, "x"));
  CHECK(!tokenEquals("x", nullptr));
  CHECK(!tokenEquals(nullptr, nullptr));
}

// ---------- bearer ----------

TEST(util_bearer) {
  const char* h = "Bearer abc123";
  CHECK(bearer(h) != nullptr);
  CHECK(bearer(h) && std::strcmp(bearer(h), "abc123") == 0);
  CHECK(bearer(h) == h + 7);
  CHECK(bearer(nullptr) == nullptr);
  CHECK(bearer("") == nullptr);
  CHECK(bearer("Basic abc") == nullptr);
  CHECK(bearer("Bearer") == nullptr);
  CHECK(bearer("Bearerabc") == nullptr);
  const char* empty = bearer("Bearer ");
  CHECK(empty && *empty == 0);
  // an empty bearer token never authenticates
  CHECK(!tokenEquals("tok", bearer("Bearer ")));
  CHECK(tokenEquals("tok", bearer("Bearer tok")));
  CHECK(!tokenEquals("tok", bearer("Basic tok")));
}

// ---------- RateLimit ----------

TEST(util_ratelimit_burst) {
  RateLimit rl(1.0f, 3.0f);
  CHECK(rl.allow(1000));
  CHECK(rl.allow(1000));
  CHECK(rl.allow(1000));
  CHECK(!rl.allow(1000));
  CHECK(!rl.allow(1000));
}

TEST(util_ratelimit_refill) {
  RateLimit rl(2.0f, 2.0f);  // 2/s
  CHECK(rl.allow(0));
  CHECK(rl.allow(0));
  CHECK(!rl.allow(0));
  CHECK(!rl.allow(100));   // 0.2 tokens
  CHECK(rl.allow(500));    // 1.0 token accumulated since t=0
  CHECK(!rl.allow(500));
  CHECK(rl.allow(1000));
  // Long idle refills only up to the cap.
  CHECK(rl.allow(100000));
  CHECK(rl.allow(100000));
  CHECK(!rl.allow(100000));
}

TEST(util_ratelimit_wrap) {
  RateLimit rl(1.0f, 1.0f);
  uint32_t t0 = 0xFFFFFC00u;  // 1024 ms before wrap
  CHECK(rl.allow(t0));
  CHECK(!rl.allow(t0 + 500));
  // 1024 + 100 ms later, past the wrap: one token is back.
  CHECK(rl.allow(uint32_t(t0 + 1124u)));
  CHECK(!rl.allow(uint32_t(t0 + 1200u)));
}

TEST(util_ratelimit_wrap_no_burst_bonus) {
  // A wrap must not look like a huge (or negative) gap.
  RateLimit rl(1.0f, 5.0f);
  uint32_t t0 = 0xFFFFFFF0u;
  for (int i = 0; i < 5; i++) CHECK(rl.allow(t0));
  CHECK(!rl.allow(t0));
  CHECK(!rl.allow(uint32_t(t0 + 0x20u)));  // 32 ms later across the wrap
}

// ---------- Ring ----------

namespace {
LogEntry entry(uint32_t at, const char* what) {
  LogEntry e; e.atMs = at; copyStr(e.what, sizeof e.what, what); return e;
}
}  // namespace

TEST(util_ring_partial) {
  Ring<4> r;
  CHECK_EQ(r.size(), size_t(0));
  CHECK_EQ(r.total(), uint32_t(0));
  r.push(entry(1, "a"));
  r.push(entry(2, "b"));
  CHECK_EQ(r.size(), size_t(2));
  CHECK_EQ(r.total(), uint32_t(2));
  CHECK_EQ(r.at(0).atMs, uint32_t(1));
  CHECK_EQ(r.at(1).atMs, uint32_t(2));
  CHECK(std::strcmp(r.at(1).what, "b") == 0);
}

TEST(util_ring_wraparound) {
  Ring<3> r;
  for (uint32_t i = 1; i <= 7; i++) r.push(entry(i, "x"));
  CHECK_EQ(r.size(), size_t(3));
  CHECK_EQ(r.total(), uint32_t(7));
  CHECK_EQ(r.at(0).atMs, uint32_t(5));  // oldest kept
  CHECK_EQ(r.at(1).atMs, uint32_t(6));
  CHECK_EQ(r.at(2).atMs, uint32_t(7));  // newest last
  // exactly full
  Ring<3> f;
  for (uint32_t i = 1; i <= 3; i++) f.push(entry(i, "y"));
  CHECK_EQ(f.size(), size_t(3));
  CHECK_EQ(f.at(0).atMs, uint32_t(1));
  CHECK_EQ(f.at(2).atMs, uint32_t(3));
  f.push(entry(4, "z"));
  CHECK_EQ(f.at(0).atMs, uint32_t(2));
  CHECK_EQ(f.at(2).atMs, uint32_t(4));
}

TEST(util_ring_size_one) {
  Ring<1> r;
  r.push(entry(1, "a"));
  r.push(entry(2, "b"));
  CHECK_EQ(r.size(), size_t(1));
  CHECK_EQ(r.total(), uint32_t(2));
  CHECK_EQ(r.at(0).atMs, uint32_t(2));
}

// ---------- copyStr ----------

TEST(util_copystr) {
  char b[4];
  std::memset(b, 'Z', sizeof b);
  copyStr(b, sizeof b, "hello");
  CHECK(std::strcmp(b, "hel") == 0);
  copyStr(b, sizeof b, "abc");
  CHECK(std::strcmp(b, "abc") == 0);
  copyStr(b, sizeof b, "ab");
  CHECK(std::strcmp(b, "ab") == 0);
  copyStr(b, sizeof b, "");
  CHECK(std::strcmp(b, "") == 0);
  std::memset(b, 'Z', sizeof b);
  copyStr(b, sizeof b, nullptr);
  CHECK_EQ(b[0], '\0');
  char one[1] = {'Q'};
  copyStr(one, 1, "abc");
  CHECK_EQ(one[0], '\0');
  char untouched[2] = {'Q', 'R'};
  copyStr(untouched, 0, "abc");  // cap 0: write nothing
  CHECK_EQ(untouched[0], 'Q');
  CHECK_EQ(untouched[1], 'R');
  LogEntry e;
  copyStr(e.source, sizeof e.source, "255.255.255.255:65535-extra");
  CHECK_EQ(std::strlen(e.source), sizeof e.source - 1);
}

// ---------- hostAllowed (DNS-rebinding guard) ----------

TEST(util_host_allowed) {
  CHECK(hostAllowed("10.0.0.42", "hidkvm"));
  CHECK(hostAllowed("10.0.0.42:80", "hidkvm"));
  CHECK(hostAllowed("100.64.0.7", "hidkvm"));
  CHECK(hostAllowed("localhost:8080", "hidkvm"));
  CHECK(hostAllowed("LOCALHOST", "hidkvm"));
  CHECK(hostAllowed("hidkvm", "hidkvm"));
  CHECK(hostAllowed("hidkvm.local", "hidkvm"));
  CHECK(hostAllowed("HIDKVM.LOCAL:80", "hidkvm"));
  CHECK(hostAllowed("[fe80::1]", "hidkvm"));
  CHECK(hostAllowed("[::1]:8080", "hidkvm"));
  CHECK(hostAllowed("", "hidkvm"));
  CHECK(hostAllowed(nullptr, "hidkvm"));
}

TEST(util_host_refused) {
  CHECK(!hostAllowed("evil.example", "hidkvm"));
  CHECK(!hostAllowed("evil.example:80", "hidkvm"));
  CHECK(!hostAllowed("hidkvm.evil.example", "hidkvm"));   // a name the attacker controls
  CHECK(!hostAllowed("hidkvm.local.evil.example", "hidkvm"));
  CHECK(!hostAllowed("xhidkvm.local", "hidkvm"));
  CHECK(!hostAllowed("10.0.0.42.nip.io", "hidkvm"));   // rebinding-as-a-service
  CHECK(!hostAllowed("1.2.3", "hidkvm"));
  CHECK(!hostAllowed("1.2.3.4.5", "hidkvm"));
  CHECK(!hostAllowed("1..2.3", "hidkvm"));
  CHECK(!hostAllowed("1234.1.1.1", "hidkvm"));
  CHECK(!hostAllowed("10.0.0.42:", "hidkvm"));
  CHECK(!hostAllowed("10.0.0.42:8o", "hidkvm"));
  CHECK(!hostAllowed("[::1]x", "hidkvm"));
  CHECK(!hostAllowed("[::1", "hidkvm"));
  std::string longHost(100, 'a');
  CHECK(!hostAllowed(longHost.c_str(), "hidkvm"));
}

// ---------- output selection ----------

TEST(util_output_parse) {
  uint8_t o = 9;
  CHECK(parseOutput("usb", o) && o == OUT_USB);
  CHECK(parseOutput("ble", o) && o == OUT_BLE);
  CHECK(parseOutput("both", o) && o == OUT_BOTH);
  o = 7;
  CHECK(!parseOutput("BLE", o) && o == 7);
  CHECK(!parseOutput("", o));
  CHECK(!parseOutput(nullptr, o));
  CHECK(!strcmp(outputName(OUT_USB), "usb"));
  CHECK(!strcmp(outputName(OUT_BLE), "ble"));
  CHECK(!strcmp(outputName(OUT_BOTH), "both"));
  CHECK(!strcmp(outputName(200), "usb"));
}
