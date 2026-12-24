// Soft key icons (v0.93, UI_SPEC 3.2): the design mockups' icons are 24 x 24
// stroked SVG paths (devdocs/ui_mockups/src); they are drawn here from the
// same path strings, scaled to the soft key's 11 px icon box.
#pragma once

#include <string>

#include "gfx/canvas.h"

namespace og::ui {

// Draws an SVG path (M L H V C S Q A Z, absolute and relative) of a 24 x 24
// view box, centred on (cx, cy) and `size` pixels wide, as 1-pixel lines.
void drawPathIcon(Canvas& c, const char* path, int cx, int cy, int size, Color col);

// The icon of a soft key label ("CUTOFF", "◀ OP", ...); nullptr if none.
const char* iconPathFor(const std::string& label);

}  // namespace og::ui
