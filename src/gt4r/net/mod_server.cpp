#include "gt4r/net/mod_server.h"

#include "base/sha256.h"
#include "net/socket.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string_view>
#include <thread>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#elif !defined(__EMSCRIPTEN__)
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace gt4r::net {

namespace {

constexpr u32 kMaxPackage = 32u << 20; // (the shared engine's kMaxPackageBytes)
constexpr size_t kMaxHead = 16384;

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// The status and the length an answer's head gives (-1: none, or not one to read).
struct Head {
    int status = 0;
    long long length = -1;
};

Head read_head(std::string_view text) {
    Head h;
    if (text.size() < 12 || text.substr(0, 7) != "HTTP/1.") return h;
    h.status = std::atoi(std::string(text.substr(9, 3)).c_str());
    bool chunked = false;
    while (!text.empty()) {
        const size_t end = text.find("\r\n");
        const std::string line = lower(std::string(text.substr(0, end)));
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 2);
        if (line.rfind("content-length:", 0) == 0) h.length = std::atoll(line.c_str() + 15);
        if (line.rfind("transfer-encoding:", 0) == 0 || line.rfind("content-encoding:", 0) == 0) chunked = true;
    }
    if (chunked) h.length = -1;
    return h;
}

#if !defined(__EMSCRIPTEN__)

constexpr int kConnectMs = 5000, kQuietMs = 10000; // (nothing for this long: given up)

// A TCP connection whose every wait ends when `dropped` is set.
class Connection {
public:
#if defined(_WIN32)
    using Fd = SOCKET;
    static constexpr Fd kNone = INVALID_SOCKET;
#else
    using Fd = int;
    static constexpr Fd kNone = -1;
#endif
    explicit Connection(const std::atomic<bool>& dropped) : dropped_(dropped) {}
    ~Connection() {
#if defined(_WIN32)
        if (fd_ != kNone) ::closesocket(fd_);
#else
        if (fd_ != kNone) ::close(fd_);
#endif
    }
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    bool open(const gt3r::net::Address& to) {
        fd_ = ::socket(to.family(), SOCK_STREAM, IPPROTO_TCP);
        if (fd_ == kNone) return false;
#if defined(_WIN32)
        u_long on = 1;
        if (::ioctlsocket(fd_, FIONBIO, &on) != 0) return false;
#else
        if (::fcntl(fd_, F_SETFL, ::fcntl(fd_, F_GETFL, 0) | O_NONBLOCK) != 0) return false;
#if defined(SO_NOSIGPIPE)
        int on = 1;
        ::setsockopt(fd_, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
#endif
        if (::connect(fd_, reinterpret_cast<const sockaddr*>(to.storage), socklen_t(to.length)) == 0) return true;
#if defined(_WIN32)
        if (::WSAGetLastError() != WSAEWOULDBLOCK) return false;
#else
        if (errno != EINPROGRESS) return false;
#endif
        if (!wait(true, kConnectMs)) return false;
        int error = 0;
        socklen_t n = sizeof error;
        return ::getsockopt(fd_, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &n) == 0 && error == 0;
    }

    bool send(std::string_view text) {
#if defined(MSG_NOSIGNAL)
        constexpr int flags = MSG_NOSIGNAL;
#else
        constexpr int flags = 0;
#endif
        while (!text.empty()) {
            const auto n = ::send(fd_, text.data(), int(text.size()), flags);
            if (n > 0) text.remove_prefix(size_t(n));
            else if (!would_block() || !wait(true, kQuietMs)) return false;
        }
        return true;
    }

    // Bytes read; 0 at the end, -1 when it broke, went quiet or was dropped.
    long receive(u8* to, size_t room) {
        for (;;) {
            if (dropped_) return -1;
            const auto n = ::recv(fd_, reinterpret_cast<char*>(to), int(room), 0);
            if (n >= 0) return long(n);
            if (!would_block() || !wait(false, kQuietMs)) return -1;
        }
    }

private:
    static bool would_block() {
#if defined(_WIN32)
        return ::WSAGetLastError() == WSAEWOULDBLOCK;
#else
        return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
    }
    bool wait(bool write, int ms) {
        for (constexpr int step = 100; ms > 0 && !dropped_; ms -= step) {
            pollfd p{};
            p.fd = fd_, p.events = write ? POLLOUT : POLLIN;
#if defined(_WIN32)
            if (::WSAPoll(&p, 1, step) > 0) return true;
#else
            if (::poll(&p, 1, step) > 0) return true;
#endif
        }
        return false;
    }
    const std::atomic<bool>& dropped_;
    Fd fd_ = kNone;
};

#endif

} // namespace

// One try: false when the server was busy (asked again a little later).
bool ServerPackage::fetch(Job& job) {
#if defined(__EMSCRIPTEN__)
    job.error = "no connection of its own in a browser";
    return true;
#else
    gt3r::net::Address to;
    if (!gt3r::net::resolve(job.server, 80, to, &job.error)) return true;
    Connection c(job.dropped);
    if (!c.open(to)) {
        job.error = "the server was not reached";
        return true;
    }
    if (!c.send("GET /api/v1/car-packages/" + job.hash + " HTTP/1.1\r\nHost: " + job.server +
                "\r\nUser-Agent: GT4R\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n")) {
        job.error = "the connection broke";
        return true;
    }
    u8 part[16384];
    std::string head;
    size_t body = std::string::npos;
    while (body == std::string::npos) {
        const long n = c.receive(part, sizeof part);
        if (n <= 0 || head.size() > kMaxHead) {
            job.error = "no answer";
            return true;
        }
        head.append(reinterpret_cast<const char*>(part), size_t(n));
        body = head.find("\r\n\r\n");
    }
    const Head h = read_head(std::string_view(head).substr(0, body));
    if (h.status == 503) {
        job.error = "the server is busy";
        return false;
    }
    if (h.status != 200 || h.length != (long long)(job.size)) {
        job.error = h.status == 404 ? "the server does not have it" : "the server's answer was " + std::to_string(h.status);
        return true;
    }
    Bytes data(head.begin() + std::ptrdiff_t(body + 4), head.end());
    data.reserve(std::max<size_t>(data.size(), job.size));
    job.received = u32(data.size());
    while (data.size() < job.size) {
        const long n = c.receive(part, sizeof part);
        if (n <= 0) {
            job.error = "the connection broke";
            return true;
        }
        data.insert(data.end(), part, part + n);
        job.received = u32(std::min<size_t>(data.size(), job.size));
    }
    if (data.size() != job.size || gt3r::sha256_hex(data) != job.hash) {
        job.error = "what came is another file";
        return true;
    }
    job.data = std::move(data);
    job.error.clear();
    return true;
#endif
}

void ServerPackage::run(Job& job) {
    static std::mutex one; // (one at a time: each then has the whole connection)
    const std::lock_guard<std::mutex> lock(one);
    for (int tries = 0; !job.dropped && !fetch(job) && tries < 4; ++tries)
        for (int i = 0; i < 20 && !job.dropped; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    if (job.error.empty() && job.data.empty()) job.error = "dropped";
    job.state.store(job.error.empty() ? State::Done : State::Failed, std::memory_order_release);
}

ServerPackage::ServerPackage(const std::string& server, const std::string& hash, u32 size) : job_(std::make_shared<Job>()) {
    job_->server = server, job_->hash = hash, job_->size = size;
    const bool named = hash.size() == 64 && hash.find_first_not_of("0123456789abcdef") == std::string::npos;
    if (!named || size == 0 || size > kMaxPackage) {
        job_->error = "not a package's name";
        job_->state = State::Failed;
        return;
    }
    try {
        std::thread([job = job_] { run(*job); }).detach();
    } catch (const std::exception& e) {
        job_->error = e.what();
        job_->state = State::Failed;
    }
}

ServerPackage::~ServerPackage() { job_->dropped = true; }

std::string mod_server() {
    const char* set = std::getenv("GT4R_MOD_SERVER");
    return set ? set : "gtmods.site"; // (set and empty: none, every car from its owner)
}

} // namespace gt4r::net
