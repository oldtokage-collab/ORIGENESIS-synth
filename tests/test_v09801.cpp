// v0.98.0.1: the caret of the text fields is drawn at the cursor (it was
// always drawn at the end: PATCH search, SAVE name / tag / author, SET
// author), and the key script (--script) the checks on the device use.
#include <string>
#include <vector>

#include "gfx/theme.h"
#include "input/text_input.h"
#include "key_script.h"
#include "session.h"
#include "test.h"

using namespace og;
using og::ui::Key;

namespace {

struct Rig {
  platform::Session s;
  double ms = 0.0;
  static platform::Options options() {
    platform::Options o;
    o.patches = std::string(OG_SOURCE_DIR) + "/patches/factory";
    o.fonts = std::string(OG_SOURCE_DIR) + "/assets/fonts";
    o.lang = "en";
    o.splash = 0;  // v0.99.36: the keys and the frames are the app's
    o.audio = false;
    return o;
  }
  Rig() : s("test", options()) {}
  void tap(Key k, const std::vector<Key>& mods = {}) {
    for (Key m : mods) s.input().keyDown(m, ms, s.actions());
    s.input().keyDown(k, ms, s.actions());
    s.handleKeys(ms);
    ms += 30.0;
    s.input().keyUp(k, ms, s.actions());
    for (Key m : mods) s.input().keyUp(m, ms, s.actions());
    s.handleKeys(ms);
    ms += 30.0;
  }
  void toPatchTab() {
    while (s.app().tab() != ui::Tab::Patch) tap(Key::Tab);
  }
  std::vector<uint32_t> frame() {
    s.draw(ms);
    return s.canvas().pixels();
  }
};

// The search field of PATCH > LIST: {62, 21, 137, 12}. The caret is a line of
// the accent colour over the field's inner rows; the field's own frame has
// the same colour, so only the columns inside count.
int searchCaretX(const std::vector<uint32_t>& px) {
  int found = -1, count = 0;
  for (int x = 62 + 3; x < 62 + 137 - 3; ++x) {
    bool line = true;
    for (int y = 21 + 3; y <= 21 + 8; ++y) line = line && px[static_cast<size_t>(y * ui::kScreenW + x)] == ui::theme::accent;
    if (line) {
      found = x;
      ++count;
    }
  }
  return count == 1 ? found : -1;
}

}  // namespace

TEST(ui, text_with_caret) {
  ui::TextInput t;
  t.begin("abc");
  CHECK(t.withCaret() == "abc|");
  ui::KeyAction left;
  left.type = ui::KeyAction::Press;
  left.key = Key::Z;
  left.mods = ui::ModFn;
  t.handle(left);
  CHECK(t.withCaret() == "ab|c");
  t.handle(left);
  t.handle(left);
  t.handle(left);  // stops at the start
  CHECK(t.withCaret() == "|abc");
  CHECK(t.withCaret("_") == "_abc");
}

TEST(ui, search_caret_follows_the_cursor) {
  Rig r;
  REQUIRE(r.s.init(""));
  r.toPatchTab();
  r.tap(Key::N, {Key::Sym});  // "/" starts the search
  r.tap(Key::K7);
  r.tap(Key::K7);
  r.tap(Key::K7);
  const int atEnd = searchCaretX(r.frame());
  REQUIRE(atEnd > 0);
  r.tap(Key::Z, {Key::Fn});  // cursor left
  const int oneLeft = searchCaretX(r.frame());
  REQUIRE(oneLeft > 0);
  CHECK(oneLeft < atEnd);  // the caret moved (before v0.98.0.1 it stayed at the end)
  r.tap(Key::Z, {Key::Fn});
  r.tap(Key::Z, {Key::Fn});
  const int atStart = searchCaretX(r.frame());
  REQUIRE(atStart > 0);
  // Before the first character, three characters (about 14 px) left of the end.
  CHECK(atStart < oneLeft);
  CHECK(atEnd - atStart >= 12 && atEnd - atStart <= 18);
  CHECK(oneLeft - atStart >= 8);  // two characters to its left
  r.tap(Key::K1);  // typed where the caret is: "1777", the caret after the 1
  CHECK(r.s.app().patchScreen().state().query == "1777");
  const int afterOne = searchCaretX(r.frame());
  CHECK(afterOne > atStart && afterOne - atStart <= 6);
  r.tap(Key::C, {Key::Fn});  // right again: after "17"
  const int afterTwo = searchCaretX(r.frame());
  CHECK(afterTwo > afterOne && afterTwo - afterOne <= 6);
  r.tap(Key::Del);  // deletes the character before the caret: the 7 after the 1
  CHECK(r.s.app().patchScreen().state().query == "177");
  CHECK_EQ(searchCaretX(r.frame()), afterOne);
}

TEST(ui, save_name_caret_follows_the_cursor) {
  Rig r;
  REQUIRE(r.s.init(""));
  r.toPatchTab();
  r.tap(Key::Esc);    // up to LIST SAVE CARD WAVES
  r.tap(Key::C);
  r.tap(Key::Enter);  // SAVE
  REQUIRE(r.s.app().patchScreen().state().page == ui::PatchScreen::Page::Save);
  const std::string before = r.s.app().patchScreen().state().name;
  REQUIRE(before.size() >= 4);
  r.tap(Key::Enter);  // NAME: typing, the cursor at the end
  const std::vector<uint32_t> a = r.frame();
  r.tap(Key::Z, {Key::Fn});
  r.tap(Key::Z, {Key::Fn});
  const std::vector<uint32_t> b = r.frame();
  // The caret left its place at the end and shows further left.
  int minX = ui::kScreenW, maxX = -1;
  for (int y = 0; y < ui::kScreenH; ++y)
    for (int x = 0; x < ui::kScreenW; ++x)
      if (a[static_cast<size_t>(y * ui::kScreenW + x)] != b[static_cast<size_t>(y * ui::kScreenW + x)]) {
        minX = std::min(minX, x);
        maxX = std::max(maxX, x);
      }
  REQUIRE(maxX >= 0);
  CHECK(minX < maxX - 4);
  r.tap(Key::Q);      // typed two characters before the end
  r.tap(Key::Enter);
  std::string want = before;
  want.insert(want.size() - 2, "q");
  CHECK(r.s.app().patchScreen().state().name == want);
}

TEST(platform, key_script) {
  std::vector<platform::ScriptStep> st;
  std::string e;
  REQUIRE(platform::parseKeyScript("tab*3 sym+n 7 fn+shift+z shot wait:250 quit", st, &e));
  REQUIRE(st.size() == 9u);
  CHECK(st[0].key == Key::Tab && st[2].key == Key::Tab && st[0].mods.empty());
  CHECK(st[3].key == Key::N && st[3].mods.size() == 1u && st[3].mods[0] == Key::Sym);
  CHECK(st[4].key == Key::K7);
  CHECK(st[5].key == Key::Z && st[5].mods.size() == 2u && st[5].mods[0] == Key::Fn && st[5].mods[1] == Key::Shift);
  CHECK(st[6].kind == platform::ScriptStep::Kind::Shot);
  CHECK(st[7].kind == platform::ScriptStep::Kind::Wait);
  CHECK_NEAR(st[7].waitMs, 250.0, 1e-9);
  CHECK(st[8].kind == platform::ScriptStep::Kind::Quit);
  st.clear();
  CHECK(!platform::parseKeyScript("tab bogus", st, &e));
  CHECK(e.find("bogus") != std::string::npos);
  CHECK(!platform::parseKeyScript("tab*0", st, &e));
  CHECK(!platform::parseKeyScript("wait:x", st, &e));

  // Through a session: the keys arrive as if pressed.
  platform::Options o = Rig::options();
  o.script = "tab tab quit";
  platform::Session s("test", o);
  REQUIRE(s.init(""));
  for (double ms = 0.0; ms < 3000.0 && !s.quitRequested(); ms += 33.0) {
    s.handleKeys(ms);
    s.draw(ms);
  }
  CHECK(s.quitRequested());
  CHECK(s.app().tab() == ui::Tab::B);
  o.script = "nonsense";
  platform::Session bad("test", o);
  CHECK(!bad.init(""));
}
