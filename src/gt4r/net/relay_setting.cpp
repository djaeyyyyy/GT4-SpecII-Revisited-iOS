#include "gt4r/net/relay_setting.h"

#include "base/config.h"

namespace gt4r {

bool former_offered_server(const std::string& server) {
    const std::string s = gt3r::to_lower(gt3r::trim(server));
    for (const char* old : {"gtmods.site", "gt3r.gameversions.com"})
        if (s == old || s == std::string(old) + ":47631") return true;
    return false;
}

std::string online_server(const gt3r::IniDocument& cfg) {
    const std::optional<std::string> s = cfg.get("online", "server");
    if (!s || former_offered_server(*s)) return kOfferedServer;
    return std::string(gt3r::trim(*s));
}

} // namespace gt4r
