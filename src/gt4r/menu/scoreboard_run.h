#pragma once

#include "gt4r/menu/game.h"

#include <string>

namespace gt4r::menu {

// Whether a finished run's best lap may go on the board, by the run alone: driven by the player throughout, in a sequence
// whose laps are whole laps of the course (no license test, mission or machine test), and to the end in a race.
bool scoreboard_run(const std::string& sequence, const RaceResult& r);

} // namespace gt4r::menu
