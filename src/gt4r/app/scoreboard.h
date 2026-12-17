#pragma once

// The online scoreboard (gtmods.site/gt4-re-specii/leaderboards): with Settings > Disc & saves > Online scoreboard on, a race
// the player drove to its end on the Spec II disc asks whether to upload its best lap. Off until the player turns it on, and
// nothing is sent without a Yes. Players are told apart by the name set in Online battle (config.ini [online] name), which has
// to be one of their own, not the one every game starts with. config.ini [scoreboard]: upload (ask / off), player (this game's
// random id, made at the first upload: only for refusing a cheater under any name), sent.<course>.<car> (the time the board has
// and the name it is under, so a slower one is not asked about).

#include "gt4r/menu/scoreboard_run.h"
#include "gt4r/net/time_upload.h"
#include "gt4r/sim/equipment.h"

#include <optional>
#include <string>
#include <vector>

namespace gt4r {

class App;

class Scoreboard {
public:
    static bool enabled(App& app);
    static void set_enabled(App& app, bool on);
    static std::string player_name(App& app);
    static bool named(App& app); // a name of the player's own
    // Whether the game may upload at all: the setting on, a name of the player's own, a plain Spec II disc, no mod that changes
    // cars' data or courses, and an official build (net::can_sign_laps).
    static bool may_upload(App& app);

    // A run starts (the race's clock at its start): the race ticket asked for when the game may upload (net::RaceTicket).
    static void start_run(App& app, const std::string& course, const std::string& car);

    // The run's best lap when it is one to ask about: may_upload, a Spec II car of the disc's, and faster than the time already
    // sent. `course`: the course's label as driven; `laps`: every lap of the run (Race::run_laps), sent with the best one.
    static std::optional<net::BestLap> candidate(App& app, const std::string& sequence, const std::string& course, const menu::RaceResult& r,
                                                 const std::vector<u32>& laps);
    static void upload(App& app, net::BestLap lap);
    // How the car driven differs from the car as sold (net::kTune* bits: settings, parts, tires), by its parts and settings as
    // the race ran it. Driving aids (TCS, ASM) do not count.
    static u8 tuning(App& app, const std::string& car, const sim::Equipment& eq);
    static void ask_for_name(); // status(): that a name must be set first
    static void no_ticket();    // status(): that the run had no race ticket (the scoreboard was not reached at its start)
    static void poll(App& app);
    // What to tell over the race's menus ("" nothing): the upload going on, and its answer for a few seconds.
    static std::string status();
};

} // namespace gt4r
