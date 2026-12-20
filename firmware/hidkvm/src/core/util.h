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

}  // namespace hk
