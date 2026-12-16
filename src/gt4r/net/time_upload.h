#pragma once

// A best lap sent to the online scoreboard: one message to the lobby directory (server/gt4r-directory, the same cookie as
// net/relay_directory.h), which hands it to the website. Sent again until answered; the same time twice is kept once.

#include "gt4r/base/types.h"
#include "net/socket.h"

#include <string>
#include <utility>

namespace gt4r::net {

struct BestLap {
    std::string player; // this game's random id (32 hex digits)
    std::string name;   // what the board shows (at most 16 bytes)
    std::string disc;   // net::online_disc's id
    std::string course, car; // the disc's labels
    u32 time_ms = 0;
    std::string version; // the game's
    bool operator==(const BestLap&) const = default;
};

class TimeUpload {
public:
    enum class State { Idle, Sending, Saved, Slower, Refused, Failed };
    static constexpr double kRetryMs = 1500, kGiveUpMs = 12000; // (the directory waits up to 3 s for the website)

    // Where the directory is ("host" or "host:port"); empty: GT4R_DIRECTORY_HOST, else gtmods.site.
    void set_server(std::string server) { server_ = std::move(server); }
    void start(BestLap lap);
    void poll(); // every frame
    State state() const { return state_; }
    const BestLap& lap() const { return lap_; }
    int rank() const { return rank_; }                // Saved, Slower: the kept time's place on its track (0: not told)
    const std::string& error() const { return error_; } // Refused, Failed
    // An answer not yet taken (the caller notes a kept time once).
    bool take_answer() { return std::exchange(fresh_, false); }

private:
    void send();
    void end(State s, std::string error = {});

    std::string server_, error_;
    gt3r::net::Address address_;
    gt3r::net::UdpSocket socket_;
    BestLap lap_;
    State state_ = State::Idle;
    double started_ms_ = 0, sent_ms_ = 0;
    u64 cookie_ = 0;
    int rank_ = 0;
    bool fresh_ = false;
};

TimeUpload& time_upload();

} // namespace gt4r::net
