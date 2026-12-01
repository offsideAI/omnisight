// A tiny test harness: enough to register cases, compare values and report
// failures with file and line, with no dependency to fetch.
#pragma once

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace omnitest {

struct Case {
  const char* name;
  std::function<void()> run;
};

inline std::vector<Case>& cases() {
  static std::vector<Case> all;
  return all;
}

inline int& failures() {
  static int count = 0;
  return count;
}

struct Registrar {
  Registrar(const char* name, std::function<void()> run) { cases().push_back({name, std::move(run)}); }
};

inline void fail(const char* file, int line, const std::string& message) {
  ++failures();
  std::printf("    FAIL %s:%d  %s\n", file, line, message.c_str());
}

/** Run every case whose name contains `filter` (all when empty). Returns the process exit code. */
inline int runAll(const std::string& filter = "") {
  int ran = 0, failed = 0;
  for (const Case& c : cases()) {
    if (!filter.empty() && std::string(c.name).find(filter) == std::string::npos) continue;
    const int before = failures();
    std::printf("[ RUN  ] %s\n", c.name);
    std::fflush(stdout);
    c.run();
    ++ran;
    if (failures() != before) {
      ++failed;
      std::printf("[ FAIL ] %s\n", c.name);
    } else {
      std::printf("[  OK  ] %s\n", c.name);
    }
  }
  std::printf("\n%d cases, %d failed\n", ran, failed);
  return failed == 0 && ran > 0 ? 0 : 1;
}

}  // namespace omnitest

#define TEST(name)                                                            \
  static void test_##name();                                                  \
  static omnitest::Registrar registrar_##name(#name, test_##name);            \
  static void test_##name()

#define CHECK(condition)                                                      \
  do {                                                                        \
    if (!(condition)) omnitest::fail(__FILE__, __LINE__, "CHECK(" #condition ")"); \
  } while (0)

#define CHECK_MSG(condition, message)                                         \
  do {                                                                        \
    if (!(condition)) omnitest::fail(__FILE__, __LINE__, std::string("CHECK(" #condition ") ") + (message)); \
  } while (0)

#define CHECK_NEAR(actual, expected, tolerance)                               \
  do {                                                                        \
    const double a_ = static_cast<double>(actual), e_ = static_cast<double>(expected); \
    if (!(std::fabs(a_ - e_) <= (tolerance))) {                               \
      char buffer_[256];                                                      \
      std::snprintf(buffer_, sizeof(buffer_), "CHECK_NEAR(" #actual ", " #expected "): got %.10g, want %.10g +/- %g", a_, e_, static_cast<double>(tolerance)); \
      omnitest::fail(__FILE__, __LINE__, buffer_);                            \
    }                                                                         \
  } while (0)

#define CHECK_EQ(actual, expected)                                            \
  do {                                                                        \
    if (!((actual) == (expected))) omnitest::fail(__FILE__, __LINE__, "CHECK_EQ(" #actual ", " #expected ")"); \
  } while (0)
