// The race's random numbers (the generator at 0x621AE8) and the grid drawn from them: the opponents from an event's pool and
// the paints the race chooses, as the program draws them from its start.

#include "test_framework.h"

#include "gt4r/formats/db/race_events.h"
#include "gt4r/menu/race_natives.h"
#include "gt4r/race/start_rule.h"
#include "gt4r/sim/ai/entrant.h"
#include "gt4r/sim/ai/grid.h"
#include "gt4r/sim/ai/run.h"

#include <cstdio>

using namespace gt4r;

namespace {

Disc* gt4_disc() {
    for (Disc* d : test::reference_discs())
        if (d->info().game == Game::GT4 && sim::Program::load(*d).known()) return d;
    return nullptr;
}

} // namespace

TEST(ai_race_random_steps) {
    // From its start word: 17 x + 0x11 each step, the value x ^ (x turned by 16 bits), as a number in [0, 1).
    sim::ai::RaceRandom r;
    CHECK(r.state() == 0x12345678u);
    const u32 v = r.bits();
    const u32 x = 0x12345678u * 17u + 0x11u;
    CHECK(r.state() == x);
    CHECK(v == (x ^ ((x << 16) | (x >> 16))));
    sim::ai::RaceRandom s;
    for (int i = 0; i < 10000; ++i) {
        const float f = s.next().host();
        CHECK(f >= 0.0f && f < 1.0f);
    }
}

TEST(ai_disc_grid_drawn_as_the_original) {
    Disc* disc = gt4_disc();
    if (!disc) SKIP("needs the Gran Turismo 4 disc (GT4R_DISC)");
    db::SpecDb db = sim::ai::open_specdb(*disc);
    const sim::Program program = sim::Program::load(*disc);
    const db::RaceEvents events(db, [disc](const std::string& path) -> std::optional<Bytes> {
        const gt3r::Volume::Entry* e = disc->volume().find(path);
        return e ? std::optional<Bytes>(disc->volume().read(*e)) : std::nullopt;
    });
    // The Sunday Cup's first race (am_sunday_0001, a pool of 25) as the first race after the program's start, the player's
    // Fiat Panda in its paint 2: the original's grid on its pre-race page (the reference's saved state): Punto HGT Abarth in
    // paint 3, 106 S16 in 4, xB in 2, Polo GTI in 0, 147 Twinspark in 5, the generator's word then 0x9FD59BA6 (30 draws on).
    menu::RaceRequest req;
    req.race = "am_sunday_0001", req.car = "panda_super_ie_90", req.paint = 2;
    sim::ai::RaceRandom r;
    const std::vector<sim::ai::GridEntry> grid = sim::ai::grid_for(events, req, r);
    const std::vector<sim::Equipment> eq = sim::ai::grid_equipment(db, program, events, grid, r);
    const char* cars[] = {"punto_hgt_abarth_00", "_106_s16_03", "xb_15z_x_2wd_03", "polo_gti_5d_01", "_147_20_twinspark_02", "panda_super_ie_90"};
    const int paints[] = {3, 4, 2, 0, 5, 2};
    CHECK(grid.size() == 6 && eq.size() == 6);
    std::printf("  ");
    for (size_t i = 0; i < grid.size() && i < eq.size() && i < 6; ++i) {
        std::printf(" %s %d", grid[i].car.c_str(), eq[i].b(0x18));
        CHECK(grid[i].car == cars[i]);
        CHECK(eq[i].b(0x18) == paints[i]);
    }
    std::printf("; word %08X\n", r.state());
    CHECK(r.state() == 0x9FD59BA6u);
}

// The opponents the scripts chose: entries 1 to overwrite_enemy_num with a car. None when an event page leaves
// overwrite_enemy_num 0, though the table still holds an earlier race's entries.
TEST(ai_scripted_entries) {
    menu::RaceRequest q;
    q.entries = {"ka_01", "s2000_01", "", "rs200_84", "nil", "m3_04"};
    q.overwrite_enemy_num = 0;
    CHECK(sim::ai::scripted_entries(q).empty());
    q.overwrite_enemy_num = 3;
    CHECK((sim::ai::scripted_entries(q) == std::vector<size_t>{1, 3}));
    q.overwrite_enemy_num = 9;
    CHECK((sim::ai::scripted_entries(q) == std::vector<size_t>{1, 3, 5}));
    q.overwrite_enemy_num = -1;
    CHECK(sim::ai::scripted_entries(q).empty());
}

// Every championship of the disc draws its field from a pool of its first race's row, whatever its series' row holds (Spec II:
// none for jp_jgtc300_0500, jp_jgtc500_0800 and pr_clubman_race_0400, one car for ex_eightcyl_0500).
TEST(ai_disc_championship_fields) {
    for (Disc* disc : test::reference_discs()) {
        if (disc->info().game != Game::GT4) continue;
        db::SpecDb db = sim::ai::open_specdb(*disc);
        const db::RaceEvents events(db, [disc](const std::string& path) -> std::optional<Bytes> {
            const gt3r::Volume::Entry* e = disc->volume().find(path);
            return e ? std::optional<Bytes>(disc->volume().read(*e)) : std::nullopt;
        });
        int championships = 0;
        for (const std::string& label : events.labels()) {
            const std::string first = race::championship_race_code(label, 1);
            if (!menu::is_championship(label) || !events.event(first)) continue;
            ++championships;
            const std::string from = sim::ai::field_race(events, first, label);
            CHECK(from == first);
            CHECK(!events.pool(*events.event(from)).empty());
        }
        CHECK(championships > 20);
        if (disc->info().specii) {
            const std::string from = sim::ai::field_race(events, "jp_jgtc300_0501", "jp_jgtc300_0500");
            for (const db::Opponent& o : events.pool(*events.event(from)))
                CHECK(o.car == "arta_garaiya_03" || o.car == "cusco_impreza_03" || o.car == "mrs_autobacs_00" || o.car == "razo_silvia_01" ||
                      o.car == "amemiya_aspara_rx7_04" || o.car == "wedssport_celica_03");
        }
        return;
    }
    SKIP("needs the Gran Turismo 4 disc (GT4R_DISC)");
}

TEST(ai_championship_labels) {
    CHECK(menu::is_championship("jp_jgtc300_0500") && menu::is_championship("ex_formula_1200"));
    CHECK(!menu::is_championship("jp_jgtc300_0501") && !menu::is_championship("am_sunday_0001"));
    CHECK(!menu::is_championship("eventgen_0000") && !menu::is_championship("") && !menu::is_championship("0500"));
}
