#include "gt4r/net/time_upload.h"

#include "gt4r/net/relay_directory.h"
#include "net/protocol.h"
#include "net/rendezvous.h"

#include <cstdlib>
#include <cstring>

namespace gt4r::net {

namespace {

namespace rv = gt3r::net;
constexpr char kMagic[] = {'G', 'T', '4', 'D'};
constexpr u8 kVersion = 1, kChallenge = 6, kError = 7, kSubmitTime = 8, kTimeResult = 9;
constexpr size_t kRequestSize = 1200;

} // namespace

void TimeUpload::start(BestLap lap) {
    lap_ = std::move(lap);
    state_ = State::Sending, rank_ = 0, error_.clear(), fresh_ = false;
    started_ms_ = rv::now_ms();
    std::string why, host = server_;
    if (host.empty()) {
        const char* configured = std::getenv("GT4R_DIRECTORY_HOST");
        host = configured && *configured ? configured : "gtmods.site";
    }
    socket_.close();
    if ((!address_.valid() && !rv::resolve(host, RelayDirectory::kPort, address_, &why)) || !socket_.open_for(address_, &why))
        return end(State::Failed, why.empty() ? "the scoreboard could not be reached" : why);
    send();
}

void TimeUpload::send() {
    rv::Writer w;
    for (char c : kMagic) w.u8_(u8(c));
    w.u8_(kVersion), w.u8_(kSubmitTime), rv::put_u64(w, cookie_);
    w.str(lap_.player), w.str(lap_.name), w.str(lap_.disc), w.str(lap_.course), w.str(lap_.car);
    w.u32_(lap_.time_ms), w.str(lap_.version);
    if (w.data.size() < kRequestSize) w.data.resize(kRequestSize, 0);
    socket_.send_to(address_, w.data);
    sent_ms_ = rv::now_ms();
}

void TimeUpload::end(State s, std::string error) {
    state_ = s, error_ = std::move(error), fresh_ = true;
    socket_.close();
}

void TimeUpload::poll() {
    if (state_ != State::Sending) return;
    u8 bytes[1400];
    for (int i = 0; i < 8 && state_ == State::Sending; ++i) {
        rv::Address from;
        const size_t n = socket_.recv_from(from, bytes, sizeof bytes);
        if (n == 0) break;
        if (from != address_ || n < 6 || std::memcmp(bytes, kMagic, 4) != 0 || bytes[4] != kVersion) continue;
        rv::Reader r(ByteSpan(bytes + 6, n - 6));
        const u64 cookie = rv::get_u64(r);
        if (!r.ok()) continue;
        if (bytes[5] == kChallenge) {
            if (cookie != cookie_) cookie_ = cookie, send();
        } else if (bytes[5] == kError) {
            const std::string text = r.str();
            end(State::Failed, r.ok() ? text : "an answer that does not read");
        } else if (bytes[5] == kTimeResult) {
            const u8 status = r.u8_();
            const int rank = r.u16_();
            const std::string text = r.str();
            if (!r.ok() || status < 1 || status > 4) continue;
            rank_ = rank;
            end(status == 1 ? State::Saved : status == 2 ? State::Slower : status == 3 ? State::Refused : State::Failed, text);
        }
    }
    if (state_ != State::Sending) return;
    const double now = rv::now_ms();
    if (now - started_ms_ >= kGiveUpMs) end(State::Failed, "the scoreboard did not answer");
    else if (now - sent_ms_ >= kRetryMs) send();
}

TimeUpload& time_upload() {
    static TimeUpload upload;
    return upload;
}

} // namespace gt4r::net
