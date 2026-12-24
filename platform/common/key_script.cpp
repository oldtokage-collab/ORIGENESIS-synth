#include "key_script.h"

#include <cstdlib>
#include <sstream>

namespace og::platform {

namespace {

og::ui::Key keyByName(const std::string& name) {
  for (int k = 1; k < static_cast<int>(og::ui::Key::kCount); ++k)
    if (name == og::ui::keyName(static_cast<og::ui::Key>(k))) return static_cast<og::ui::Key>(k);
  return og::ui::Key::None;
}

}  // namespace

bool parseKeyScript(const std::string& text, std::vector<ScriptStep>& out, std::string* error) {
  std::istringstream in(text);
  std::string word;
  auto fail = [&] {
    if (error) *error = "key script: \"" + word + "\" is not understood";
    return false;
  };
  while (in >> word) {
    ScriptStep st;
    if (word == "shot") {
      st.kind = ScriptStep::Kind::Shot;
      out.push_back(st);
      continue;
    }
    if (word == "quit") {
      st.kind = ScriptStep::Kind::Quit;
      out.push_back(st);
      continue;
    }
    if (word.rfind("wait:", 0) == 0) {
      st.kind = ScriptStep::Kind::Wait;
      st.waitMs = std::atof(word.c_str() + 5);
      if (st.waitMs <= 0.0) return fail();
      out.push_back(st);
      continue;
    }
    // [MOD+]...KEY[*N]
    std::string keys = word;
    int times = 1;
    const size_t star = keys.rfind('*');
    if (star != std::string::npos) {
      times = std::atoi(keys.c_str() + star + 1);
      keys.erase(star);
      if (times < 1 || times > 200) return fail();
    }
    double holdMs = 0.0;  // v0.98.3: KEY~MS
    const size_t tilde = keys.rfind('~');
    if (tilde != std::string::npos) {
      holdMs = std::atof(keys.c_str() + tilde + 1);
      keys.erase(tilde);
      if (holdMs <= 0.0 || holdMs > 60000.0) return fail();
    }
    std::vector<og::ui::Key> parts;
    size_t at = 0;
    while (at <= keys.size()) {
      const size_t plus = keys.find('+', at);
      const std::string name = keys.substr(at, plus == std::string::npos ? std::string::npos : plus - at);
      const og::ui::Key k = keyByName(name);
      if (k == og::ui::Key::None) return fail();
      parts.push_back(k);
      if (plus == std::string::npos) break;
      at = plus + 1;
    }
    st.kind = ScriptStep::Kind::Tap;
    st.key = parts.back();
    parts.pop_back();
    st.mods = parts;
    st.holdMs = holdMs;
    for (int i = 0; i < times; ++i) out.push_back(st);
  }
  return true;
}

}  // namespace og::platform
