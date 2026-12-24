// The key table as a list for the manual (og_help, docs/keys/; v0.99.34).
#include "help_export.h"

#include "help_table.h"
#include "i18n.h"

namespace og::ui {

namespace {

std::string say(const std::string& id) { return tr(("help." + id).c_str()); }

const char* whenNote(HelpWhen w) {
  switch (w) {
    case HelpWhen::GlitchHold: return " (PERF › GLITCH › KEY: HOLD)";
    case HelpWhen::GlitchToggle: return " (PERF › GLITCH › KEY: TOGGLE)";
    case HelpWhen::TapeHold: return " (PERF › TAPE › KEY: HOLD)";
    case HelpWhen::TapeToggle: return " (PERF › TAPE › KEY: TOGGLE)";
    default: return "";
  }
}

std::string caps(const std::string& keys) {  // "N|M" -> `N` `M`
  std::string s = "`";
  for (const char ch : keys) {
    if (ch == '|') s += "` `";
    else s += ch;
  }
  return s + "`";
}

std::string table(const HelpList& l) {
  std::string s = "| | |\n|---|---|\n";
  for (int i = 0; i < l.count; ++i) s += "| " + caps(l.keys[i].keys) + " | " + say(l.keys[i].text) + whenNote(l.keys[i].when) + " |\n";
  return s + "\n";
}

}  // namespace

std::string helpMarkdown() {
  std::string s = "# ORIGENESIS: " + say("ui.title") + "\n\n";
  s += "<!-- Written by og_help from ui/help_table.cpp and lang/" + languageCode() + ".json: do not edit. -->\n\n";
  s += "## " + say("ui.any") + "\n\n" + table(helpAny());
  s += "## " + say("ui.fn") + "\n\n" + table(helpFn());
  s += "## KEYS (`ctrl`)\n\n" + table(*helpList("keys"));
  int n = 0;
  const HelpScene* all = helpScenes(&n);
  for (int i = 0; i < n; ++i) {
    std::string title = all[i].title;
    if (const size_t at = title.find("{0}"); at != std::string::npos) title.replace(at, 3, "A / B / C");
    if (const size_t at = title.find("{1}"); at != std::string::npos) title.replace(at, 3, "1 / 2");
    s += "## " + title + "\n\n";
    if (const HelpList* l = helpList(all[i].keys)) s += table(*l);
    const std::string groups = all[i].softs;
    if (!groups.empty()) {
      s += "| 4 – 8 | |\n|---|---|\n";
      for (size_t at = 0; at < groups.size();) {
        const size_t end = groups.find(' ', at) == std::string::npos ? groups.size() : groups.find(' ', at);
        if (const HelpGroup* g = helpGroup(groups.substr(at, end - at)))
          for (int k = 0; k < g->count; ++k)
            s += std::string("| ") + g->softs[k].label + " | " + say(g->softs[k].text) + whenNote(g->softs[k].when) + " |\n";
        at = end + 1;
      }
      s += "\n";
    }
    if (all[i].note[0] != '\0') s += say(all[i].note) + "\n\n";
  }
  s.pop_back();
  return s;
}

}  // namespace og::ui
