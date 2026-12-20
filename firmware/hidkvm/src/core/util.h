// Small pure helpers: token check, rate limit, activity ring. Host-tested.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <string>

namespace hk {

// Constant-time compare for the API token. Empty expected token never matches.
inline bool tokenEquals(const char* expected, const char* given) {
  if (!expected || !given) return false;
  size_t le = strlen(expected), lg = strlen(given);
  if (le == 0) return false;
  uint8_t diff = uint8_t(le != lg);
  for (size_t i = 0; i < le; i++) diff |= uint8_t(expected[i] ^ (i < lg ? given[i] : 0));
  return diff == 0;
}

// Host header allowlist, the DNS-rebinding guard: a page on evil.example that rebinds its
// name to the board still sends "Host: evil.example". Allowed: an IPv4 or [IPv6] literal,
// localhost (SSH tunnels), and the board's own names. Optional ":port". Empty = allowed
// (HTTP/1.0 clients; a browser always sends Host). `name` is the mDNS name, e.g. "hidkvm".
inline bool hostAllowed(const char* host, const char* name) {
  if (!host || !*host) return true;
  char h[64];
  size_t n = 0;
  if (host[0] == '[') {  // [v6]:port
    const char* e = strchr(host, ']');
    return e && e[1] == 0 ? true : (e && e[1] == ':');
  }
  for (; host[n] && host[n] != ':'; n++) {
    if (n >= sizeof h - 1) return false;
    char c = host[n];
    h[n] = (c >= 'A' && c <= 'Z') ? char(c + 32) : c;
  }
  h[n] = 0;
  if (host[n] == ':') {  // port: digits only
    const char* p = host + n + 1;
    if (!*p) return false;
    for (; *p; p++) if (*p < '0' || *p > '9') return false;
  }
  int dots = 0, digits = 0;
  bool ipv4 = n > 0;
  for (size_t i = 0; i < n && ipv4; i++) {
    if (h[i] == '.') { if (!digits) ipv4 = false; dots++; digits = 0; }
    else if (h[i] >= '0' && h[i] <= '9') { if (++digits > 3) ipv4 = false; }
    else ipv4 = false;
  }
  if (ipv4 && dots == 3 && digits) return true;
  if (!strcmp(h, "localhost")) return true;
  size_t ln = strlen(name);
  if (!strcmp(h, name)) return true;
  return n == ln + 6 && !strncmp(h, name, ln) && !strcmp(h + ln, ".local");
}

// "Bearer <token>" -> pointer to <token>, or nullptr.
inline const char* bearer(const char* header) {
  if (!header || strncmp(header, "Bearer ", 7) != 0) return nullptr;
  return header + 7;
}

// Token bucket: `rate` tokens per second, burst `cap`. Time in ms.
class RateLimit {
 public:
  RateLimit(float ratePerSec, float cap) : rate_(ratePerSec), cap_(cap), tokens_(cap) {}
  bool allow(uint32_t nowMs) {
    if (started_) {
      uint32_t dt = nowMs - last_;
      tokens_ += rate_ * float(dt) / 1000.0f;
      if (tokens_ > cap_) tokens_ = cap_;
    }
    started_ = true;
    last_ = nowMs;
    if (tokens_ >= 1.0f) { tokens_ -= 1.0f; return true; }
    return false;
  }
 private:
  float rate_, cap_, tokens_;
  uint32_t last_ = 0;
  bool started_ = false;
};

struct LogEntry {
  uint32_t atMs = 0;
  char source[16] = {0};   // client IP or "serial"
  char what[64] = {0};     // masked summary
  bool ok = false;
  uint32_t durMs = 0;
};

// Fixed-size ring of the most recent entries; newest last in snapshot order.
template <size_t N>
class Ring {
 public:
  void push(const LogEntry& e) { buf_[head_] = e; head_ = (head_ + 1) % N; if (count_ < N) count_++; total_++; }
  size_t size() const { return count_; }
  uint32_t total() const { return total_; }
  // i = 0 is the oldest kept entry.
  const LogEntry& at(size_t i) const { return buf_[(head_ + N - count_ + i) % N]; }
 private:
  LogEntry buf_[N];
  size_t head_ = 0, count_ = 0;
  uint32_t total_ = 0;
};

inline void copyStr(char* dst, size_t cap, const char* src) {
  if (!cap) return;
  size_t n = src ? strlen(src) : 0;
  if (n >= cap) n = cap - 1;
  if (n) memcpy(dst, src, n);
  dst[n] = 0;
}

// Where HID reports go. Usb = the cable to the target; Ble = Bluetooth LE HID, which
// leaves the target's port free (iPad: its USB-C then carries screenshots); Both = each.
enum Output : uint8_t { OUT_USB = 0, OUT_BLE = 1, OUT_BOTH = 2 };

inline const char* outputName(uint8_t o) {
  return o == OUT_BLE ? "ble" : o == OUT_BOTH ? "both" : "usb";
}

inline bool parseOutput(const char* s, uint8_t& out) {
  if (!s) return false;
  if (!strcmp(s, "usb")) { out = OUT_USB; return true; }
  if (!strcmp(s, "ble")) { out = OUT_BLE; return true; }
  if (!strcmp(s, "both")) { out = OUT_BOTH; return true; }
  return false;
}

}  // namespace hk
