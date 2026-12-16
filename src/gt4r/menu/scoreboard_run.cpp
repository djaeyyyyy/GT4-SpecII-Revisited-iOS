#include "gt4r/menu/scoreboard_run.h"

namespace gt4r::menu {

bool scoreboard_run(const std::string& sequence, const RaceResult& r) {
    const bool race = sequence == "single_race" || sequence == "solo_event" || sequence == "championship";
    const bool laps = sequence == "time_trial" || sequence == "freerun" || sequence == "practice"; // (left when the player likes)
    return (laps || (race && r.finished)) && !r.watched && !(r.bspec_distance_m > 0) && r.best_lap_ms > 0;
}

} // namespace gt4r::menu
