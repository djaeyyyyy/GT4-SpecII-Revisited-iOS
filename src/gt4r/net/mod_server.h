#pragma once

// A mod car's package from the mod server (docs/specs/net.md "Mod cars"): GET /api/v1/car-packages/<its SHA-256> on
// gtmods.site, which has the cars of every public mod. Plain HTTP on a thread of its own: what comes is taken only when it has
// the SHA-256 asked for. A car the server lacks (a private mod, one never uploaded) fails here and is asked of its owner.

#include "gt4r/base/types.h"

#include <atomic>
#include <memory>
#include <string>

namespace gt4r::net {

class ServerPackage {
public:
    enum class State { Coming, Done, Failed };

    // `server`: "host" or "host:port" (80 when not given).
    ServerPackage(const std::string& server, const std::string& hash, u32 size);
    ~ServerPackage();
    ServerPackage(const ServerPackage&) = delete;
    ServerPackage& operator=(const ServerPackage&) = delete;

    State state() const { return job_->state.load(std::memory_order_acquire); }
    u32 received() const { return job_->received.load(std::memory_order_relaxed); }
    Bytes take() { return std::move(job_->data); }         // once, when Done
    const std::string& error() const { return job_->error; } // when Failed

private:
    struct Job {
        std::string server, hash;
        u32 size = 0;
        std::atomic<State> state{State::Coming};
        std::atomic<u32> received{0};
        std::atomic<bool> dropped{false};
        Bytes data;
        std::string error;
    };
    static void run(Job& job);
    static bool fetch(Job& job);
    std::shared_ptr<Job> job_; // (its thread keeps it: a name lookup cannot be broken off)
};

// The server asked: gtmods.site, or GT4R_MOD_SERVER.
std::string mod_server();

} // namespace gt4r::net
