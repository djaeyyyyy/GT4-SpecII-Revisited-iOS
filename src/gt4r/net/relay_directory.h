#pragma once

#include "gt4r/base/types.h"
#include "net/protocol.h"
#include "net/socket.h"

#include <string>
#include <vector>

namespace gt4r::net {

// Public lobby listings are separate from relay session codes: the directory only helps players discover sessions; joining
// still goes through the relay's normal version and session checks.
struct DirectoryLobby {
    std::string relay, code, name, disc, track, track_name;
    std::vector<std::string> players;
    std::vector<int> positions, laps; // 0 until known; positions are 1-based during a race
    int player_limit = gt3r::net::kMaxPlayers;
    bool racing = false;
    bool operator==(const DirectoryLobby&) const = default;
};

class RelayDirectory {
public:
    static constexpr u16 kPort = 47632;
    static constexpr int kPageSize = 8;

    RelayDirectory();
    ~RelayDirectory();
    RelayDirectory(const RelayDirectory&) = delete;
    RelayDirectory& operator=(const RelayDirectory&) = delete;

    // The app uses one directory for hosts and browsers. Lobby data is refreshed every few seconds and expires server-side.
    void publish(DirectoryLobby lobby);
    void withdraw();
    void browse(const std::string& relay, const std::string& disc, u16 offset = 0);
    void stop_browsing() { browsing_ = false; browse_body_.clear(); found_.clear(); total_ = 0; }
    void poll();
    const std::vector<DirectoryLobby>& found() const { return found_; }
    int total() const { return total_; }
    u16 offset() const { return offset_; }
    bool browsing() const { return browsing_; }
    const std::string& error() const { return error_; }

private:
    bool open();
    void send(u8 type, const std::vector<u8>& body);
    void receive();
    void retry(u8 type);
    void send_publish();
    void send_withdraw();
    void send_browse();

    gt3r::net::Address server_address_;
    gt3r::net::UdpSocket socket_;
    DirectoryLobby published_;
    std::vector<DirectoryLobby> found_;
    std::vector<u8> publish_body_, withdraw_body_, browse_body_;
    std::string relay_filter_, disc_filter_, error_;
    double last_publish_ms_ = -1e9, last_browse_ms_ = -1e9;
    double asked_ms_ = -1; // the oldest request without an answer yet (-1: none)
    u64 cookie_ = 0;
    int total_ = 0;
    u16 offset_ = 0;
    bool have_publish_ = false, browsing_ = false;
};

RelayDirectory& relay_directory();
// A relay as the directory knows it: lower case, without the default port (an IPv6 address in [] keeps its port).
std::string directory_relay(const std::string& relay);

} // namespace gt4r::net
