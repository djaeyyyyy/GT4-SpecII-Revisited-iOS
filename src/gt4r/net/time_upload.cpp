#include "gt4r/net/time_upload.h"

#include "gt4r/net/relay_directory.h"
#include "base/sha256.h"
#include "gt4r_scores_key.h"
#include "net/protocol.h"
#include "net/rendezvous.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>

namespace gt4r::net {

namespace {

namespace rv = gt3r::net;
constexpr char kMagic[] = {'G', 'T', '4', 'D'};
constexpr u8 kVersion = 1, kChallenge = 6, kError = 7, kSubmitTime = 8, kTimeResult = 9, kTicketRequest = 10, kTicket = 11, kBoardRequest = 12, kBoard = 13;
constexpr size_t kRequestSize = 1200, kMaxLaps = 200;

// This build's key, as cmake/scores_key.cmake scrambled it (byte i at (i * 13 + 5) % 32, XORed with its place's mask).
constexpr u8 kScrambled[] = {GT4R_SCORES_KEY_BYTES 0};

std::vector<u8> build_key() {
    if (sizeof kScrambled != 33) return {};
    std::vector<u8> key(32);
    for (int i = 0; i < 32; ++i) {
        const int at = (i * 13 + 5) % 32;
        key[i] = u8(kScrambled[at] ^ ((at * 73 + 41) % 256));
    }
    return key;
}

std::string hex(const u8* p, size_t n) {
    std::string out;
    for (size_t i = 0; i < n; ++i) out += "0123456789abcdef"[p[i] >> 4], out += "0123456789abcdef"[p[i] & 15];
    return out;
}

std::array<u8, 32> hmac_sha256(ByteSpan key, const std::string& message) {
    std::array<u8, 64> block{};
    if (key.size() > block.size()) {
        const std::array<u8, 32> k = gt3r::sha256(key);
        std::memcpy(block.data(), k.data(), k.size());
    } else if (!key.empty()) {
        std::memcpy(block.data(), key.data(), key.size());
    }
    std::array<u8, 64> inner, outer;
    for (size_t i = 0; i < 64; ++i) inner[i] = block[i] ^ 0x36, outer[i] = block[i] ^ 0x5C;
    gt3r::Sha256 a;
    a.update(ByteSpan(inner.data(), inner.size()));
    a.update(ByteSpan(reinterpret_cast<const u8*>(message.data()), message.size()));
    const std::array<u8, 32> first = a.finish();
    gt3r::Sha256 b;
    b.update(ByteSpan(outer.data(), outer.size()));
    b.update(ByteSpan(first.data(), first.size()));
    return b.finish();
}

std::string directory_host(const std::string& server) {
    if (!server.empty()) return server;
    const char* configured = std::getenv("GT4R_DIRECTORY_HOST");
    return configured && *configured ? configured : "gtmods.site";
}

void begin(rv::Writer& w, u8 kind, u64 cookie) {
    for (char c : kMagic) w.u8_(u8(c));
    w.u8_(kVersion), w.u8_(kind), rv::put_u64(w, cookie);
}

} // namespace

bool can_sign_laps() { return !build_key().empty(); }

std::string lap_signature(ByteSpan key, const BestLap& lap) {
    std::string laps;
    for (u32 l : lap.laps) laps += (laps.empty() ? "" : ",") + std::to_string(l);
    std::string message = "specii-lap-v1";
    for (const std::string& part : {lap.player, lap.name, lap.disc, lap.course, lap.car, std::to_string(lap.time_ms), laps, lap.version, lap.ticket,
                                    std::to_string(lap.tune)})
        message += "\n" + part;
    const std::array<u8, 32> mac = hmac_sha256(key, message);
    return hex(mac.data(), mac.size());
}

std::string lap_signature(const BestLap& lap) {
    const std::vector<u8> key = build_key();
    return key.empty() ? std::string() : lap_signature(ByteSpan(key.data(), key.size()), lap);
}

void RaceTicket::start(std::string player, std::string course, std::string car) {
    player_ = std::move(player), course_ = std::move(course), car_ = std::move(car);
    ticket_.clear(), state_ = State::Asking, started_ms_ = rv::now_ms();
    std::string why;
    socket_.close();
    if ((!address_.valid() && !rv::resolve(directory_host(server_), RelayDirectory::kPort, address_, &why)) || !socket_.open_for(address_, &why)) {
        state_ = State::Failed;
        return;
    }
    send();
}

void RaceTicket::send() {
    rv::Writer w;
    begin(w, kTicketRequest, cookie_);
    w.str(player_), w.str(course_), w.str(car_);
    if (w.data.size() < kRequestSize) w.data.resize(kRequestSize, 0);
    socket_.send_to(address_, w.data);
    sent_ms_ = rv::now_ms();
}

void RaceTicket::poll() {
    if (state_ != State::Asking) return;
    u8 bytes[1400];
    for (int i = 0; i < 8 && state_ == State::Asking; ++i) {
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
            state_ = State::Failed;
        } else if (bytes[5] == kTicket) {
            const u8 status = r.u8_();
            std::string ticket = r.str();
            if (!r.ok()) continue;
            state_ = status == 1 && !ticket.empty() ? State::Ready : State::Failed;
            ticket_ = std::move(ticket);
        }
    }
    if (state_ != State::Asking) return socket_.close();
    const double now = rv::now_ms();
    if (now - started_ms_ >= TimeUpload::kGiveUpMs) state_ = State::Failed, socket_.close();
    else if (now - sent_ms_ >= TimeUpload::kRetryMs) send();
}

void BoardQuery::start(std::string course, Tune tune) {
    course_ = std::move(course), tune_ = tune;
    rows_.clear(), state_ = State::Asking, started_ms_ = rv::now_ms();
    std::string why;
    socket_.close();
    if ((!address_.valid() && !rv::resolve(directory_host(server_), RelayDirectory::kPort, address_, &why)) || !socket_.open_for(address_, &why)) {
        state_ = State::Failed;
        return;
    }
    send();
}

void BoardQuery::send() {
    rv::Writer w;
    begin(w, kBoardRequest, cookie_);
    w.str(course_), w.u8_(u8(tune_)), w.u16_(u16(rows_.size()));
    if (w.data.size() < kRequestSize) w.data.resize(kRequestSize, 0);
    socket_.send_to(address_, w.data);
    sent_ms_ = rv::now_ms();
}

bool BoardQuery::read_answer(ByteSpan body, u8& status, u16& total, u16& offset, std::vector<Row>& rows) {
    rv::Reader r(body);
    status = r.u8_(), total = r.u16_(), offset = r.u16_();
    const u8 count = r.u8_();
    std::vector<Row> got(count);
    for (Row& row : got) {
        row.course = r.str(), row.course_name = r.str(), row.player = r.str(), row.car_name = r.str();
        row.time_ms = r.u32_(), row.tuned = r.u8_() != 0;
    }
    if (!r.ok()) return false;
    rows = std::move(got);
    return true;
}

void BoardQuery::poll() {
    if (state_ != State::Asking) return;
    u8 bytes[1400];
    for (int i = 0; i < 8 && state_ == State::Asking; ++i) {
        rv::Address from;
        const size_t n = socket_.recv_from(from, bytes, sizeof bytes);
        if (n == 0) break;
        if (from != address_ || n < 14 || std::memcmp(bytes, kMagic, 4) != 0 || bytes[4] != kVersion) continue;
        rv::Reader r(ByteSpan(bytes + 6, n - 6));
        const u64 cookie = rv::get_u64(r);
        if (!r.ok()) continue;
        if (bytes[5] == kChallenge) {
            if (cookie != cookie_) cookie_ = cookie, send();
        } else if (bytes[5] == kError) {
            state_ = State::Failed;
        } else if (bytes[5] == kBoard) {
            u8 status = 0;
            u16 total = 0, offset = 0;
            std::vector<Row> got;
            if (!read_answer(ByteSpan(bytes + 14, n - 14), status, total, offset, got)) continue;
            if (status != 1) { state_ = State::Failed; break; }
            if (offset != rows_.size()) continue; // (an answer to an earlier ask)
            for (Row& row : got) rows_.push_back(std::move(row));
            if (got.empty() || rows_.size() >= total || rows_.size() >= kMaxRows) state_ = State::Ready;
            else send(); // (the next part)
            started_ms_ = rv::now_ms();
        }
    }
    if (state_ != State::Asking) return socket_.close();
    const double now = rv::now_ms();
    if (now - started_ms_ >= TimeUpload::kGiveUpMs) state_ = State::Failed, socket_.close();
    else if (now - sent_ms_ >= TimeUpload::kRetryMs) send();
}

void TimeUpload::start(BestLap lap) {
    lap_ = std::move(lap);
    state_ = State::Sending, rank_ = 0, error_.clear(), fresh_ = false;
    started_ms_ = rv::now_ms();
    std::string why, host = directory_host(server_);
    if (lap_.laps.size() > kMaxLaps) { // (200 of them, the best among them)
        const size_t best = size_t(std::min_element(lap_.laps.begin(), lap_.laps.end()) - lap_.laps.begin());
        const size_t from = std::min(best, lap_.laps.size() - kMaxLaps);
        lap_.laps = std::vector<u32>(lap_.laps.begin() + long(from), lap_.laps.begin() + long(from + kMaxLaps));
    }
    signature_ = lap_signature(lap_);
    socket_.close();
    if ((!address_.valid() && !rv::resolve(host, RelayDirectory::kPort, address_, &why)) || !socket_.open_for(address_, &why))
        return end(State::Failed, why.empty() ? "the scoreboard could not be reached" : why);
    send();
}

void TimeUpload::send() {
    rv::Writer w;
    begin(w, kSubmitTime, cookie_);
    w.str(lap_.player), w.str(lap_.name), w.str(lap_.disc), w.str(lap_.course), w.str(lap_.car);
    w.u32_(lap_.time_ms), w.str(lap_.version), w.str(lap_.ticket);
    w.u8_(u8(lap_.laps.size()));
    for (u32 l : lap_.laps) w.u32_(l);
    w.str(signature_);
    w.u8_(lap_.tune);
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
            if (!r.ok() || status < 1 || status > 5) continue;
            rank_ = rank;
            end(status == 1 ? State::Saved : status == 2 ? State::Slower : status == 3 ? State::Refused : status == 5 ? State::Held : State::Failed, text);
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

RaceTicket& race_ticket() {
    static RaceTicket ticket;
    return ticket;
}

} // namespace gt4r::net
