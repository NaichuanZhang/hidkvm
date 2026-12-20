#include "minitest.h"
int main() {
  int before = 0;
  for (auto& t : registry()) {
    before = failures();
    t.fn();
    std::printf("%s %s\n", failures() == before ? "ok  " : "FAIL", t.name);
  }
  std::printf("\n%zu tests, %d failed checks\n", registry().size(), failures());
  return failures() ? 1 : 0;
}
