// Test runner. Usage:
//   og_tests [suite-prefix | suite.name-prefix]   ("suite." = exactly that suite)
//   og_tests --list-suites
//   og_tests --check-suites SUITE...   (fails when the list and the registered suites differ)
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <set>
#include <string>
#include <system_error>

#ifdef _WIN32
#include <process.h>
#define OG_GETPID _getpid
#else
#include <unistd.h>
#define OG_GETPID getpid
#endif

#include "test.h"
#include "disk_writer.h"
#include "material_lists.h"

namespace {

std::set<std::string> registeredSuites() {
  std::set<std::string> s;
  for (const auto& t : ogtest::registry()) s.insert(t.suite);
  return s;
}

int checkSuites(int argc, char** argv) {
  std::set<std::string> listed;
  for (int i = 2; i < argc; ++i) listed.insert(argv[i]);
  const std::set<std::string> reg = registeredSuites();
  int bad = 0;
  for (const auto& s : reg) {
    if (!listed.count(s)) {
      std::printf("suite '%s' is registered but not in OG_TEST_SUITES (tests/CMakeLists.txt)\n", s.c_str());
      ++bad;
    }
  }
  for (const auto& s : listed) {
    if (!reg.count(s)) {
      std::printf("suite '%s' is in OG_TEST_SUITES but no test registers it\n", s.c_str());
      ++bad;
    }
  }
  std::printf("%zu suites registered, %zu listed, %d differences\n", reg.size(), listed.size(), bad);
  return bad == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
  og::ui::MaterialLists::setInline(true);  // v0.98.11.2: the material lists made at once
  if (argc > 1 && std::strcmp(argv[1], "--list-suites") == 0) {
    for (const auto& s : registeredSuites()) std::printf("%s\n", s.c_str());
    return 0;
  }
  if (argc > 1 && std::strcmp(argv[1], "--check-suites") == 0) return checkSuites(argc, argv);

  const std::string filter = argc > 1 ? argv[1] : "";
  const size_t dot = filter.find('.');

  // v0.98.9.3: a temporary folder of this process (suite name + process id).
  std::string tag = filter.empty() ? std::string("all") : filter;
  for (char& c : tag)
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) c = '_';
  namespace fs = std::filesystem;
  const fs::path tmp = fs::path(OG_TEST_TMP_BASE) / (tag + "_" + std::to_string(OG_GETPID()));
  std::error_code ec;
  fs::remove_all(tmp, ec);
  fs::create_directories(tmp, ec);
  ogtest::tmpDirStorage() = tmp.string();

  int run = 0;
  for (const auto& t : ogtest::registry()) {
    if (dot == std::string::npos) {
      if (!filter.empty() && std::strncmp(t.suite, filter.c_str(), filter.size()) != 0) continue;
    } else {  // v0.93: one test (or those starting so) of a suite
      if (filter.compare(0, dot, t.suite) != 0 || std::strlen(t.suite) != dot) continue;
      const std::string name = filter.substr(dot + 1);
      if (std::strncmp(t.name, name.c_str(), name.size()) != 0) continue;
    }
    const int before = ogtest::failures();
    // v0.99.9.1: an exception out of a test fails that test (with what it was)
    // and the run goes on; it used to stop the program (0xc0000409 on Windows).
    try {
      t.fn();
    } catch (const ogtest::TestAbort&) {
      if (ogtest::failures() == before) ogtest::fail(t.suite, 0, "test ended (TestAbort)");
    } catch (const std::exception& e) {
      ogtest::fail(t.suite, 0, std::string("uncaught exception in ") + t.name + ": " + e.what());
    } catch (...) {
      ogtest::fail(t.suite, 0, std::string("uncaught exception in ") + t.name);
    }
    ++run;
    std::printf("%s %s.%s\n", ogtest::failures() == before ? "[ ok ]" : "[FAIL]", t.suite, t.name);
    std::fflush(stdout);
  }
  std::printf("%d tests, %d failed checks\n", run, ogtest::failures());
  const bool ok = run > 0 && ogtest::failures() == 0;
  // v0.99.30: nothing is written behind any more. On Windows libstdc++'s remove_all()
  // never ends when a file it has listed is gone (renamed) before it gets to it.
  og::waitForDiskWrites();
  if (ok) fs::remove_all(tmp, ec);  // kept when something failed, to look at
  return ok ? 0 : 1;
}
