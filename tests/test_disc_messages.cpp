// What the player is told when the file chosen as the disc cannot be played: a missing path, a file
// that is no disc image, and (with GT4R_WRONG_DISC naming one) another game's disc image.

#include "test_framework.h"

#include "base/file.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

using namespace gt4r;

namespace {

std::string open_message(const std::string& path) {
    try {
        Disc::open(path);
    } catch (const std::exception& e) {
        return e.what();
    }
    return {};
}

bool contains(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

// No internals reach the player: file names of the disc, format words.
bool plain(const std::string& s) { return !contains(s, "CORE.") && !contains(s, ".VOL") && !contains(s, "ISO9660") && !contains(s, "volume"); }

void both16(Bytes& b, size_t at, u16 v) {
    b[at] = u8(v), b[at + 1] = u8(v >> 8), b[at + 2] = u8(v >> 8), b[at + 3] = u8(v);
}

void both32(Bytes& b, size_t at, u32 v) {
    for (size_t i = 0; i < 4; ++i) b[at + i] = u8(v >> (8 * i));
    for (size_t i = 0; i < 4; ++i) b[at + 4 + i] = u8(v >> (8 * (3 - i)));
}

size_t iso_record(Bytes& b, size_t at, u32 lba, u32 size, u8 flags, const std::string& name) {
    const size_t length = (33 + name.size() + 1) & ~size_t(1);
    b[at] = u8(length);
    b[at + 1] = 0;
    both32(b, at + 2, lba);
    both32(b, at + 10, size);
    b[at + 25] = flags;
    both16(b, at + 28, 1);
    b[at + 32] = u8(name.size());
    std::copy(name.begin(), name.end(), b.begin() + at + 33);
    return at + length;
}

std::filesystem::path online_beta_iso() {
    constexpr size_t sector = 2048;
    Bytes image(40 * sector);
    Bytes pvd(sector);
    pvd[0] = 1;
    std::copy_n("CD001", 5, pvd.begin() + 1);
    pvd[6] = 1;
    std::fill_n(pvd.begin() + 40, 32, ' ');
    std::copy_n("GRANTURISMO4", 12, pvd.begin() + 40);
    both32(pvd, 80, 40);
    both16(pvd, 120, 1);
    both16(pvd, 128, sector);
    iso_record(pvd, 156, 20, sector, 2, std::string(1, '\0'));
    std::copy(pvd.begin(), pvd.end(), image.begin() + 16 * sector);
    image[17 * sector] = 255;
    std::copy_n("CD001", 5, image.begin() + 17 * sector + 1);
    image[17 * sector + 6] = 1;

    size_t at = 20 * sector;
    at = iso_record(image, at, 20, sector, 2, std::string(1, '\0'));
    at = iso_record(image, at, 20, sector, 2, std::string(1, '\1'));
    const std::string config = "BOOT2 = cdrom0:\\SCUS_974.36;1\nVER = 1.00\nVMODE = NTSC\n";
    iso_record(image, at, 21, u32(config.size()), 0, "SYSTEM.CNF;1");
    std::copy(config.begin(), config.end(), image.begin() + 21 * sector);

    const std::filesystem::path path = std::filesystem::temp_directory_path() / "gt4r-online-beta.iso";
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(image.data()), std::streamsize(image.size()));
    return path;
}

} // namespace

TEST(disc_message_missing_file) {
    const std::string path = (std::filesystem::temp_directory_path() / "gt4r-no-such-folder" / "Gran Turismo 4.iso").string();
    const std::string m = open_message(path);
    CHECK(contains(m, "is not there"));
    CHECK(contains(m, path.c_str()));
    CHECK(contains(m, "moved or renamed"));
}

TEST(disc_message_not_a_disc_image) {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "gt4r-disc-messages";
    std::filesystem::create_directories(dir);
    for (const std::uintmax_t size : {std::uintmax_t(40), std::uintmax_t(1) << 20}) { // short, and long enough to be read as one
        const std::filesystem::path file = dir / "not a disc.iso";
        {
            std::ofstream out(file, std::ios::binary);
            for (std::uintmax_t i = 0; i < size; ++i) out.put(char('a' + i % 26));
        }
        const std::string m = open_message(file.string());
        CHECK(contains(m, "not a disc image"));
        CHECK(contains(m, ".iso or .chd"));
        CHECK(contains(m, playable_discs()));
        CHECK(plain(m));
    }
    std::filesystem::remove_all(dir);
}

TEST(disc_message_other_game) {
    const char* path = std::getenv("GT4R_WRONG_DISC"); // e.g. a Gran Turismo 3 A-Spec image
    if (!path || !gt3r::host_path_exists(path)) SKIP("GT4R_WRONG_DISC not set");
    const std::string m = open_message(path);
    CHECK(contains(m, "Gran Turismo 3 A-Spec or Gran Turismo Concept"));
    CHECK(contains(m, "Gran Turismo 4"));
    CHECK(plain(m));
}

// Only Spec II starts the game; every other release is refused, with the images that can be used.
TEST(disc_refusal_names_the_playable_discs) {
    DiscInfo info;
    info.serial = "SCUS_973.28", info.key = "SCUS-97328";
    for (const Game game : {Game::GT4, Game::Prologue}) {
        info.game = game;
        const std::string m = disc_refusal(info);
        CHECK(contains(m, game_name(game)) && contains(m, "SCUS-97328") && contains(m, playable_discs()));
        CHECK(contains(m, "Spec II with the PSP cars patch") && contains(m, "USA") && contains(m, "Japan / South Korea"));
        CHECK(plain(m));
    }
    info.specii = true;
    CHECK(disc_refusal(info).empty());
    for (const std::unique_ptr<Disc>& d : test::discs()) CHECK(disc_refusal(d->info()).empty() == (d->info().serial == "SCUS_974.36"));
}

TEST(disc_message_online_beta_not_supported) {
    const std::filesystem::path path = online_beta_iso();
    const std::string m = open_message(path.string());
    CHECK(contains(m, "Gran Turismo 4 Online Public Beta"));
    CHECK(contains(m, "patched with Spec II"));
    CHECK(contains(m, playable_discs()));
    std::filesystem::remove(path);
}
