// PC keyboard -> Cardputer Zero physical keys (UI_SPEC 16.2), by scancode
// (the key's position, whatever the PC layout). The table is in
// docs/simulator.md.
#pragma once

#include <SDL3/SDL_scancode.h>

#include "input/keys.h"

namespace og::sim {

ui::Key keyFor(SDL_Scancode sc);

// PC arrows are fn + F / Z / X / C (the arrows printed on the device).
ui::Key arrowKeyFor(SDL_Scancode sc);

}  // namespace og::sim
