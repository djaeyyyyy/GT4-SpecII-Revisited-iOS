#include "gt4r/app/scoreboard.h"

#include "gt4r/app/app.h"
#include "gt4r/formats/db/mod_cars.h"
#include "gt4r/net/identity.h"
#include "gt4r/net/version_check.h"
#include "gt4r/race/race_display.h"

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
double answered_ms = -1e9, name_asked_ms = -1e9;

std::string sent_key(const net::BestLap& lap) { return "sent." + lap.course + "." + lap.car; }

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

} // namespace

bool Scoreboard::enabled(App& app) { return app.config().get(kSection, "upload").value_or("off") == "ask"; }

void Scoreboard::set_enabled(App& app, bool on) {
    app.config().set(kSection, "upload", on ? "ask" : "off");
    app.save_config();
}

std::string Scoreboard::player_name(App& app) { return net::online_name(app.config().get("online", "name")); }

bool Scoreboard::named(App& app) { return gt3r::to_lower(player_name(app)) != gt3r::to_lower(net::kDefaultOnlineName); }

void Scoreboard::ask_for_name() { name_asked_ms = gt3r::net::now_ms(); }

std::optional<net::BestLap> Scoreboard::candidate(App& app, const std::string& sequence, const std::string& course, const menu::RaceResult& r) {
    // (A scripted run asks only with a directory of its own named, as net/time_upload.cpp reads it: never for the public board.)
    const char* directory = std::getenv("GT4R_DIRECTORY_HOST");
    if (app.scripted() && !(directory && *directory)) return std::nullopt;
    if (!enabled(app) || !app.disc() || !app.disc()->info().specii || !app.db() || !app.vfs() || !menu::scoreboard_run(sequence, r)) return std::nullopt;
    const std::optional<gt3r::net::OnlineDisc> disc = net::online_disc(app.disc()->info());
    net::BestLap lap;
    for (const menu::RaceResult::Finisher& f : r.order)
        if (f.entry == 0) lap.car = f.car;
    if (!disc || course.empty() || lap.car.empty() || app.db()->mod_cars().def(lap.car) || laps_modded(app)) return std::nullopt;
    lap.disc = disc->id, lap.course = course, lap.time_ms = r.best_lap_ms;
    lap.name = player_name(app), lap.version = net::this_version().to_string();
    const std::string sent = app.config().get(kSection, sent_key(lap)).value_or(""); // "<ms> <name>"
    const int ms = std::atoi(sent.c_str());
    if (ms > 0 && lap.time_ms >= u32(ms) && sent == std::to_string(ms) + " " + lap.name) return std::nullopt;
    return lap;
}

void Scoreboard::upload(App& app, net::BestLap lap) {
    std::string id = app.config().get(kSection, "player").value_or("");
    if (id.size() != 32) {
        id = new_player_id();
        app.config().set(kSection, "player", id);
        app.save_config();
    }
    lap.player = id;
    LOG_INFO("Scoreboard: sending %s on %s with %s", race::format_lap_time(lap.time_ms).c_str(), lap.course.c_str(), lap.car.c_str());
    net::time_upload().start(std::move(lap));
}

void Scoreboard::poll(App& app) {
    net::TimeUpload& up = net::time_upload();
    up.poll();
    if (!up.take_answer()) return;
    answered_ms = gt3r::net::now_ms();
    LOG_INFO("Scoreboard: %s", status().c_str());
    if (up.state() != net::TimeUpload::State::Saved) return;
    app.config().set(kSection, sent_key(up.lap()), std::to_string(up.lap().time_ms) + " " + up.lap().name);
    app.save_config();
}

std::string Scoreboard::status() {
    using State = net::TimeUpload::State;
    const net::TimeUpload& up = net::time_upload();
    if (gt3r::net::now_ms() - name_asked_ms <= kStatusMs) return "Set your name in Online battle to upload your best laps";
    if (up.state() == State::Sending) return "Uploading your best lap...";
    if (up.state() == State::Idle || gt3r::net::now_ms() - answered_ms > kStatusMs) return {};
    switch (up.state()) {
    case State::Saved: return "Best lap uploaded" + (up.rank() > 0 ? ": number " + std::to_string(up.rank()) + " on this track" : std::string());
    case State::Slower: return "Your time on the scoreboard is already faster";
    case State::Refused: return "Not uploaded: " + up.error();
    default: return "Upload failed: " + up.error();
    }
}

} // namespace gt4r
