// Tiny self-contained test framework (no third-party dependency).
#pragma once

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace ogtest {

struct TestCase {
  const char* suite;
  const char* name;
  std::function<void()> fn;
};

inline std::vector<TestCase>& registry() {
  static std::vector<TestCase> r;
  return r;
}

inline int& failures() {
  static int f = 0;
  return f;
}

// v0.98.9.3: this process's own temporary folder (set by main before any test
// runs), so suites run in parallel by ctest never remove each other's files.
inline std::string& tmpDirStorage() {
  static std::string s;
  return s;
}
inline const char* tmpDir() { return tmpDirStorage().c_str(); }

struct Registrar {
  Registrar(const char* suite, const char* name, std::function<void()> fn) {
    registry().push_back({suite, name, std::move(fn)});
  }
};

// v0.99.9.1: thrown to end a test that cannot go on (its failure already
// counted); main catches it and goes on to the next test.
struct TestAbort {};

inline void fail(const char* file, int line, const std::string& msg) {
  ++failures();
  std::printf("    FAIL %s:%d: %s\n", file, line, msg.c_str());
}

}  // namespace ogtest

#define OG_TEST_TMP_DIR (::ogtest::tmpDir())

#define OG_CAT2(a, b) a##b
#define OG_CAT(a, b) OG_CAT2(a, b)

#define TEST(suite, name)                                                        \
  static void OG_CAT(test_##suite##_, name)();                                   \
  static ogtest::Registrar OG_CAT(reg_##suite##_, name)(#suite, #name,           \
                                                        OG_CAT(test_##suite##_, name)); \
  static void OG_CAT(test_##suite##_, name)()

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) ogtest::fail(__FILE__, __LINE__, "CHECK(" #cond ")"); \
  } while (0)

#define REQUIRE(cond)                                                    \
  do {                                                                   \
    if (!(cond)) {                                                       \
      ogtest::fail(__FILE__, __LINE__, "REQUIRE(" #cond ")");            \
      return;                                                            \
    }                                                                    \
  } while (0)

#define CHECK_NEAR(a, b, tol)                                                          \
  do {                                                                                 \
    const double og_a_ = static_cast<double>(a), og_b_ = static_cast<double>(b);       \
    if (!(std::fabs(og_a_ - og_b_) <= static_cast<double>(tol))) {                     \
      char og_buf_[256];                                                               \
      std::snprintf(og_buf_, sizeof og_buf_, "CHECK_NEAR(%s, %s): %.9g vs %.9g (tol %g)", \
                    #a, #b, og_a_, og_b_, static_cast<double>(tol));                   \
      ogtest::fail(__FILE__, __LINE__, og_buf_);                                       \
    }                                                                                  \
  } while (0)

#define CHECK_EQ(a, b)                                                            \
  do {                                                                            \
    const auto og_a_ = (a);                                                       \
    const auto og_b_ = (b);                                                       \
    if (!(og_a_ == og_b_)) {                                                      \
      ogtest::fail(__FILE__, __LINE__,                                            \
                   std::string("CHECK_EQ(" #a ", " #b "): ") + std::to_string(og_a_) + \
                       " vs " + std::to_string(og_b_));                           \
    }                                                                             \
  } while (0)
