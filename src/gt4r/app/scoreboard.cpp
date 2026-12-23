#include "gt4r/app/scoreboard.h"

#include "gt4r/app/app.h"
#include "gt4r/formats/db/mod_cars.h"
#include "gt4r/net/identity.h"
#include "gt4r/net/version_check.h"
#include "gt4r/race/race_display.h"
#include "gt4r/sim/car_spec.h"
#include "gt4r/sim/program.h"

#include "base/config.h"
#include "base/log.h"
#include "net/socket.h"
#include "vfs/vfs.h"

#include <algorithm>
#include <cstdlib>
#include <random>

namespace gt4r {

namespace {

constexpr const char* kSection = "scoreboard";
constexpr double kStatusMs = 6000;
double answered_ms = -1e9, told_ms = -1e9;
std::string told; // a notice of status()'s, shown from told_ms

// (stock and tuned laps are kept apart on the board)
std::string sent_key(const net::BestLap& lap) { return "sent." + lap.course + "." + lap.car + (lap.tune ? ".tuned" : ""); }

// A mod that replaces the disc's car data or a course's files: its laps are not the disc's.
bool laps_modded(App& app) {
    for (const gt3r::ModInfo& m : app.vfs()->mods()) {
        if (!m.active()) continue;
        if (!m.courses.empty()) return true;
        for (const std::string& f : m.files)
            if (f.starts_with("specdb") || f.starts_with("crs/")) return true;
    }
    return false;
}

std::string new_player_id() {
    std::random_device random;
    std::string id;
    for (int i = 0; i < 32; ++i) id += "0123456789abcdef"[random() & 15];
    return id;
}

// This game's random id (made at the first need): only for the website to refuse a banned game under any name.
std::string player_id(App& app) {
    std::string id = app.config().get(kSection, "player").value_or("");
    if (id.size() != 32) {
        id = new_player_id();
        app.config().set(kSection, "player", id);
        app.save_config();
    }
    return id;
}

} // namespace

// (On unless the player turns it off: the game still asks before each upload.)
bool Scoreboard::enabled(App& app) { return app.config().get(kSection, "upload").value_or("ask") == "ask"; }

void Scoreboard::set_enabled(App& app, bool on) {
    app.config().set(kSection, "upload", on ? "ask" : "off");
    app.save_config();
}

std::string Scoreboard::player_name(App& app) { return net::online_name(app.config().get("online", "name")); }

bool Scoreboard::named(App& app) { return gt3r::to_lower(player_name(app)) != gt3r::to_lower(net::kDefaultOnlineName); }

void Scoreboard::ask_for_name() { told = "Set your name in Online battle to upload your best laps", told_ms = gt3r::net::now_ms(); }

void Scoreboard::no_ticket() { told = "Not uploaded: the scoreboard could not be reached when the race started", told_ms = gt3r::net::now_ms(); }

bool Scoreboard::may_upload(App& app) {
    // (A scripted run uploads only with a directory of its own named, as net/time_upload.cpp reads it: never to the public board.)
    const char* directory = std::getenv("GT4R_DIRECTORY_HOST");
    if (app.scripted() && !(directory && *directory)) return false;
    // (Every Spec II disc: made from the USA or the Japan / South Korea Online Beta, with or without the PSP cars patch.)
    // (No name yet still counts: the run gets its ticket and, after it, the game asks for a name: race screen ask_best_lap.)
    return enabled(app) && net::can_sign_laps() && app.disc() && app.disc()->info().specii && app.db() && app.vfs() && !laps_modded(app);
}

void Scoreboard::start_run(App& app, const std::string& course, const std::string& car) {
    if (course.empty() || car.empty() || !may_upload(app) || app.db()->mod_cars().def(car)) return;
    net::race_ticket().start(player_id(app), course, car);
}

std::optional<net::BestLap> Scoreboard::candidate(App& app, const std::string& sequence, const std::string& course, const menu::RaceResult& r,
                                                  const std::vector<u32>& laps) {
    // (each reason a run is not offered is logged: a player's "it never asked" can be traced in gt4r.log)
    const auto no = [&](const char* why, const char* tell = nullptr) -> std::optional<net::BestLap> {
        LOG_INFO("Scoreboard: %s run on %s not offered: %s", sequence.c_str(), course.c_str(), why);
        if (tell) told = tell, told_ms = gt3r::net::now_ms(); // (the player is told why, after the race as other notices)
        return std::nullopt;
    };
    if (!enabled(app)) return std::nullopt; // (turned off: nothing to say)
    if (!menu::scoreboard_run(sequence, r)) return no("not a run the board takes (or no lap finished)");
    if (!may_upload(app)) {
        if (laps_modded(app))
            return no("a mod changes cars' data or courses", "Not for the leaderboard: a mod that changes cars' data or tracks is turned on");
        return no("not a signed build, or not a Spec II disc");
    }
    net::BestLap lap;
    for (const menu::RaceResult::Finisher& f : r.order)
        if (f.entry == 0) lap.car = f.car;
    if (course.empty() || lap.car.empty()) return no("its track or car is not known");
    if (app.db()->mod_cars().def(lap.car)) return no("a mod car", "Not for the leaderboard: mod cars cannot go on it");
    lap.disc = "gt4:" + app.disc()->info().digest; // (by the disc's files: the website keeps it with the time)
    lap.course = course, lap.time_ms = r.best_lap_ms;
    if (!r.equipment) return no("the car's parts are not known");
    lap.tune = tuning(app, lap.car, *r.equipment);
    // The run's laps hold its best (the flow's own best lap, taken at the line as these are).
    lap.laps = laps;
    if (std::find(lap.laps.begin(), lap.laps.end(), lap.time_ms) == lap.laps.end()) {
        std::string list;
        for (u32 ms : laps) list += " " + std::to_string(ms);
        LOG_INFO("Scoreboard: best lap %u, the run's laps:%s", r.best_lap_ms, list.c_str());
        return no("its best lap is not among the run's laps");
    }
    if (const net::RaceTicket& t = net::race_ticket(); t.state() == net::RaceTicket::State::Ready && t.is_for(course, lap.car)) lap.ticket = t.ticket();
    lap.player = player_id(app);
    lap.name = player_name(app), lap.version = net::this_version().to_string();
    const std::string sent = app.config().get(kSection, sent_key(lap)).value_or(""); // "<ms> <name>"
    const int ms = std::atoi(sent.c_str());
    if (ms > 0 && lap.time_ms >= u32(ms) && sent == std::to_string(ms) + " " + lap.name) return no("not faster than the lap already uploaded");
    return lap;
}

void Scoreboard::upload(App&, net::BestLap lap) {
    LOG_INFO("Scoreboard: sending %s on %s with %s", race::format_lap_time(lap.time_ms).c_str(), lap.course.c_str(), lap.car.c_str());
    net::time_upload().start(std::move(lap));
}

void Scoreboard::poll(App& app) {
    net::TimeUpload& up = net::time_upload();
    up.poll();
    net::race_ticket().poll();
    if (!up.take_answer()) return;
    answered_ms = gt3r::net::now_ms();
    LOG_INFO("Scoreboard: %s", status().c_str());
    if (up.state() != net::TimeUpload::State::Saved && up.state() != net::TimeUpload::State::Held) return;
    app.config().set(kSection, sent_key(up.lap()), std::to_string(up.lap().time_ms) + " " + up.lap().name);
    app.save_config();
}

u8 Scoreboard::tuning(App& app, const std::string& car, const sim::Equipment& eq) {
    sim::Equipment stock;
    try {
        if (!app.disc() || !app.db() || !sim::stock_car(*app.db(), sim::Program::load(*app.disc()), car, stock)) return net::kTuneParts;
    } catch (const std::exception& e) {
        LOG_WARN("Scoreboard: the stock %s: %s", car.c_str(), e.what());
        return net::kTuneParts;
    }
    using E = sim::Equipment;
    u8 tune = 0;
    std::string differ;
    for (u32 slot = E::Brake; slot < E::GearRatios; slot += 8) {
        if (slot == E::Wheel || eq.part(slot) == stock.part(slot)) continue; // (the wheels' look)
        tune |= slot == E::FrontTire || slot == E::RearTire ? net::kTuneTires : net::kTuneParts;
        differ += " part@" + std::to_string(slot);
    }
    for (u32 o = E::GearRatios; o <= E::GripAdd; ++o) {
        if ((o >= E::TcscIndex && o < E::Ballast) || eq.b(o) == stock.b(o)) continue; // (the driving aids)
        tune |= net::kTuneSetup;
        differ += " setting@" + std::to_string(o);
    }
    LOG_INFO("Scoreboard: %s as driven: %s%s", car.c_str(), tune ? "tuned:" : "stock", differ.c_str());
    return tune;
}

std::string Scoreboard::status() {
    using State = net::TimeUpload::State;
    const net::TimeUpload& up = net::time_upload();
    if (gt3r::net::now_ms() - told_ms <= kStatusMs) return told;
    if (up.state() == State::Sending) return "Uploading your best lap...";
    if (up.state() == State::Idle || gt3r::net::now_ms() - answered_ms > kStatusMs) return {};
    switch (up.state()) {
    case State::Saved: return "Best lap uploaded" + (up.rank() > 0 ? ": number " + std::to_string(up.rank()) + " on this track" : std::string());
    case State::Slower: return "Your time on the scoreboard is already faster";
    case State::Held: return "Best lap uploaded: it waits for a check by the site's administrators";
    case State::Refused: return "Not uploaded: " + up.error();
    default: return "Upload failed: " + up.error();
    }
}

} // namespace gt4r
