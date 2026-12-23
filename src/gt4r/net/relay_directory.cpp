#include "gt4r/net/relay_directory.h"

#include "net/protocol.h"
#include "net/rendezvous.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>

namespace gt4r::net {

namespace {

namespace rv = gt3r::net;
constexpr char kMagic[] = {'G', 'T', '4', 'D'};
constexpr u8 kVersion = 1;
enum : u8 { kPublish = 1, kWithdraw = 2, kBrowse = 3, kAck = 4, kListings = 5, kChallenge = 6, kError = 7 };
constexpr size_t kRequestSize = 1200;
constexpr double kPublishEveryMs = 5000, kBrowseEveryMs = 10000;
// A request with no answer for this long: the next goes from a new socket. Some networks stop letting the answers in about
// 30 seconds after a socket's first packet, whatever it sends since; the directory asks for a new cookie every 30 to 60 s, so
// a lobby there went off its list about a minute after it was made. (Short of the directory's 20 s for a silent lobby.)
constexpr double kSilentMs = 3000;

rv::Writer begin(u8 type, u64 cookie) {
    rv::Writer w;
    for (char c : kMagic) w.u8_(u8(c));
    w.u8_(kVersion), w.u8_(type), rv::put_u64(w, cookie);
    return w;
}

} // namespace

std::string directory_relay(const std::string& relay) {
    // The directory matches relays by their text: one relay is written one way whatever the player typed
    // ("Relay.GTMods.site", "relay.gtmods.site:47631" and "relay.gtmods.site" list each other's lobbies).
    std::string s = relay;
    s.erase(0, s.find_first_not_of(" \t"));
    s.erase(s.find_last_not_of(" \t") + 1);
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    const std::string port = ":" + std::to_string(gt3r::net::kDefaultRelayPort);
    if (s.size() > port.size() && s.compare(s.size() - port.size(), port.size(), port) == 0 && s.find(']') == std::string::npos &&
        s.find(':') == s.size() - port.size())
        s.resize(s.size() - port.size());
    return s.substr(0, 96);
}

RelayDirectory::RelayDirectory() = default;
RelayDirectory::~RelayDirectory() = default;

bool RelayDirectory::open() {
    if (socket_.is_open()) return true;
    const char* configured = std::getenv("GT4R_DIRECTORY_HOST");
    const std::string host = configured && *configured ? configured : "gtmods.site";
    std::string why;
    // (The address is looked up once: a lookup may take long, and a race may be on.)
    if ((!server_address_.valid() && !rv::resolve(host, kPort, server_address_, &why)) || !socket_.open_for(server_address_, &why)) {
        error_ = why.empty() ? "The lobby directory could not be reached" : why;
        return false;
    }
    error_.clear();
    return true;
}

void RelayDirectory::send(u8 type, const std::vector<u8>& body) {
    if (!open()) return;
    rv::Writer w = begin(type, cookie_);
    w.bytes(ByteSpan(body.data(), body.size()));
    if (w.data.size() < kRequestSize) w.data.resize(kRequestSize, 0);
    if (!socket_.send_to(server_address_, w.data)) error_ = "Could not contact the lobby directory";
    if (asked_ms_ < 0) asked_ms_ = rv::now_ms();
}

void RelayDirectory::send_publish() {
    if (!have_publish_) return;
    send(kPublish, publish_body_);
    last_publish_ms_ = rv::now_ms();
}

void RelayDirectory::send_withdraw() {
    if (withdraw_body_.empty()) return;
    send(kWithdraw, withdraw_body_);
}

void RelayDirectory::send_browse() {
    if (browse_body_.empty()) return;
    send(kBrowse, browse_body_);
    last_browse_ms_ = rv::now_ms();
}

void RelayDirectory::publish(DirectoryLobby lobby) {
    lobby.code = rv::normalize_code(lobby.code);
    lobby.relay = directory_relay(lobby.relay);
    if (!rv::valid_code(lobby.code) || lobby.relay.empty() || lobby.disc.empty()) return;
    if (lobby.players.size() > gt3r::net::kMaxPlayers) lobby.players.resize(gt3r::net::kMaxPlayers);
    lobby.positions.resize(lobby.players.size());
    lobby.laps.resize(lobby.players.size());
    lobby.player_limit = std::clamp(lobby.player_limit, 2, gt3r::net::kMaxPlayers);
    published_ = std::move(lobby);
    have_publish_ = true;

    rv::Writer body;
    body.str(published_.relay.substr(0, 96));
    body.str(published_.code);
    body.str(published_.name.substr(0, 32));
    body.str(published_.disc.substr(0, 80));
    body.str(published_.track.substr(0, 80));
    body.str(published_.track_name.substr(0, 96));
    body.u8_(u8(published_.players.size()));
    for (size_t i = 0; i < published_.players.size(); ++i) {
        body.str(published_.players[i].substr(0, 32));
        body.u8_(u8(std::clamp(published_.positions[i], 0, 255)));
        body.u8_(u8(std::clamp(published_.laps[i], 0, 255)));
    }
    body.u8_(u8(published_.player_limit));
    body.u8_(published_.racing ? 1 : 0);
    publish_body_ = std::move(body.data);

    rv::Writer removal;
    removal.str(published_.relay.substr(0, 96)), removal.str(published_.code);
    withdraw_body_ = std::move(removal.data);

    const double now = rv::now_ms();
    if (now - last_publish_ms_ >= kPublishEveryMs) send_publish();
}

void RelayDirectory::withdraw() {
    if (!have_publish_) return;
    send_withdraw();
    have_publish_ = false;
    publish_body_.clear(), withdraw_body_.clear();
    last_publish_ms_ = -1e9;
}

void RelayDirectory::browse(const std::string& relay, const std::string& disc, u16 offset) {
    relay_filter_ = directory_relay(relay), disc_filter_ = disc.substr(0, 80);
    offset_ = offset;
    rv::Writer body;
    body.str(relay_filter_), body.str(disc_filter_), body.u16_(offset_);
    browse_body_ = std::move(body.data);
    browsing_ = true;
    found_.clear(), total_ = 0;
    send_browse();
}

void RelayDirectory::retry(u8 type) {
    if (type == kPublish && have_publish_) send_publish();
    else if (type == kWithdraw && !withdraw_body_.empty()) send_withdraw();
    else if (type == kBrowse && browsing_) send_browse();
}

void RelayDirectory::receive() {
    u8 bytes[1400];
    for (int i = 0; i < 32; ++i) {
        gt3r::net::Address from;
        const size_t n = socket_.recv_from(from, bytes, sizeof bytes);
        if (n == 0) break;
        if (from != server_address_ || n < 6 || std::memcmp(bytes, kMagic, 4) != 0 || bytes[4] != kVersion) continue;
        asked_ms_ = -1;
        const u8 type = bytes[5];
        rv::Reader r(ByteSpan(bytes + 6, n - 6));
        const u64 response_cookie = rv::get_u64(r);
        if (!r.ok()) continue;
        if (type == kChallenge) {
            cookie_ = response_cookie;
            const u8 request = r.u8_();
            if (r.ok()) retry(request);
            continue;
        }
        if (type == kAck) {
            error_.clear();
            continue;
        }
        if (type == kError) {
            error_ = r.str();
            if (!r.ok()) error_ = "The lobby directory returned an invalid response";
            continue;
        }
        if (type != kListings) continue;
        const int total = r.u16_();
        const u16 offset = r.u16_();
        const size_t count = std::min<size_t>(r.u8_(), kPageSize);
        std::vector<DirectoryLobby> rows;
        rows.reserve(count);
        for (size_t k = 0; k < count && r.ok(); ++k) {
            DirectoryLobby lobby;
            lobby.relay = r.str(), lobby.code = r.str(), lobby.name = r.str(), lobby.track = r.str(), lobby.track_name = r.str();
            const int players = r.u8_();
            lobby.player_limit = r.u8_();
            lobby.racing = r.u8_() != 0;
            lobby.disc = disc_filter_;
            if (players < 0 || players > gt3r::net::kMaxPlayers || lobby.player_limit < 2 ||
                lobby.player_limit > gt3r::net::kMaxPlayers || !rv::valid_code(lobby.code)) {
                rows.clear();
                break;
            }
            lobby.players.resize(size_t(players));
            rows.push_back(std::move(lobby));
        }
        if (!r.ok()) continue;
        found_ = std::move(rows), total_ = std::max(0, total), offset_ = offset;
        error_.clear();
    }
}

void RelayDirectory::poll() {
    if (have_publish_ && rv::now_ms() - last_publish_ms_ >= kPublishEveryMs) send_publish();
    if (browsing_ && rv::now_ms() - last_browse_ms_ >= kBrowseEveryMs) send_browse();
    if (socket_.is_open()) receive();
    if (asked_ms_ >= 0 && rv::now_ms() - asked_ms_ >= kSilentMs) {
        socket_.close();
        asked_ms_ = -1;
        if (have_publish_) send_publish();
        if (browsing_) send_browse();
    }
}

RelayDirectory& relay_directory() {
    static RelayDirectory directory;
    return directory;
}

} // namespace gt4r::net
