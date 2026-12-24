// v0.99.9.1: the JSON of an HTTP response, read in a test.
#pragma once

#include <string>

#include <nlohmann/json.hpp>

#include "test.h"

namespace ogtest {

// The body as JSON. An empty body (no reply before the receive timeout) or one
// that is not whole JSON (a reply cut off) fails the test at the caller's line,
// saying what came, and ends the test like REQUIRE (TestAbort, caught by main).
// It never lets nlohmann's parse_error out of the test (that stopped the whole
// test program with 0xc0000409).
inline nlohmann::json responseJson(const std::string& body, const char* expr, const char* file, int line) {
  nlohmann::json j = nlohmann::json::parse(body, nullptr, false);
  if (!j.is_discarded()) return j;
  std::string msg = std::string("RESPONSE_JSON(") + expr + "): ";
  if (body.empty()) {
    msg += "empty response (no reply, or the receive timed out)";
  } else {
    msg += "not whole JSON (" + std::to_string(body.size()) + " bytes, cut off?): " +
           body.substr(0, 120) + (body.size() > 120 ? "..." : "");
  }
  fail(file, line, msg);
  throw TestAbort{};
}

}  // namespace ogtest

#define RESPONSE_JSON(body) (::ogtest::responseJson((body), #body, __FILE__, __LINE__))
