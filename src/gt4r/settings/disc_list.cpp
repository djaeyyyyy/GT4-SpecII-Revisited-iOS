#include "gt4r/settings/disc_list.h"

#include "platform/recent_discs.h"

#include <string>
#include <utility>
#include <vector>

namespace gt4r::settings {

namespace rd = gt3r::platform;

bool take_specii_discs(gt3r::IniDocument& config, gt3r::IniDocument& own) {
    const std::string current = config.get("game", "disc").value_or("");
    std::vector<std::string> list = rd::load_recent_discs(config);
    if (list.empty() && !current.empty()) list.push_back(current);
    std::vector<std::string> ours, theirs;
    std::vector<std::pair<std::string, rd::DiscRecord>> records;
    bool current_is_ours = false;
    for (const std::string& path : list) {
        const std::optional<rd::DiscRecord> record = rd::load_disc_record(config, path);
        if (!record || record->serial != "SCUS_974.36") {
            theirs.push_back(path);
            continue;
        }
        ours.push_back(path), records.emplace_back(path, *record);
        if (rd::same_disc_path(path, current)) current_is_ours = true;
    }
    if (ours.empty()) return false;
    own.set("game", "disc", ours.front());
    rd::save_recent_discs(own, ours);
    for (const auto& [path, record] : records) rd::save_disc_record(own, path, record);
    rd::save_recent_discs(config, theirs);
    if (current_is_ours) {
        if (theirs.empty()) config.remove("game", "disc");
        else config.set("game", "disc", theirs.front());
    }
    return true;
}

} // namespace gt4r::settings
