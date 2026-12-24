// Screenshots (UI_SPEC 16.2): the canvas as PNG at 1x and 3x, and the font
// folder lookup shared by the simulator and the tools.
#pragma once

#include <string>

#include "gfx/canvas.h"

namespace og::ui {

// Writes `<base>_1x.png` and `<base>_3x.png`. False with `error` on failure.
bool saveScreenshot(const Canvas& c, const std::string& base, std::string* error = nullptr);
// v0.99.29 (S1): the same on the disk thread (the screen does not wait); how
// it went goes to the log.
void saveScreenshotInBackground(const Canvas& c, const std::string& base, const std::string& program);

// The font folder: `explicitDir` if given, else assets/fonts next to the
// working directory or the program, else the source tree's.
std::string findFontDir(const std::string& explicitDir, const std::string& programPath = "");
// A folder of the project (e.g. "patches/factory"): `explicitDir` if given,
// else `rel` under the working directory, the program's parents or the
// source tree.
std::string findProjectDir(const std::string& rel, const std::string& explicitDir, const std::string& programPath = "");
// v0.91.1: the data folder laid out like the device's ORIGENESIS/ (Patches/,
// Samples/, Tapes/, Images/, Tables/; SPEC 16): `explicitDir` if given, else
// the build's data folder (build/data, made by the og_data target).
std::string findDataDir(const std::string& explicitDir);

}  // namespace og::ui
