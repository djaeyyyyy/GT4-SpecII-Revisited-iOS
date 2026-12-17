// A mod car's package from the mod server (docs/specs/net.md "Mod cars"), against a server of the test's own on this machine:
// taken whole or not at all, and asked of the car's owner when the server has not got it.

#include "test_framework.h"

#if !defined(_WIN32)

#include "gt4r/net/lobby.h"
#include "gt4r/net/mod_server.h"

#include "base/sha256.h"
#include "net_ports.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <string>
#include <thread>

using namespace gt4r;
using gt3r::net::Session;

namespace {

// Answers each request with the text of its path (404 for another).
class Server {
public:
    std::map<std::string, std::string> answers;
    std::atomic<int> asked{0};
    std::string address;

    void start() {
        fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET, a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t n = sizeof a;
        CHECK(::bind(fd_, reinterpret_cast<sockaddr*>(&a), n) == 0 && ::listen(fd_, 8) == 0);
        ::getsockname(fd_, reinterpret_cast<sockaddr*>(&a), &n);
        address = "127.0.0.1:" + std::to_string(ntohs(a.sin_port));
        thread_ = std::thread([this] { serve(); });
    }
    ~Server() {
        if (fd_ < 0) return;
        ::shutdown(fd_, SHUT_RDWR);
        thread_.join();
        ::close(fd_);
    }

private:
    void serve() {
        for (int c; (c = ::accept(fd_, nullptr, nullptr)) >= 0; ::close(c)) {
            std::string in;
            char part[1024];
            while (in.find("\r\n\r\n") == std::string::npos) {
                const ssize_t n = ::recv(c, part, sizeof part, 0);
                if (n <= 0) break;
                in.append(part, size_t(n));
            }
            ++asked;
            const size_t from = in.find(' ') + 1;
            const auto it = answers.find(in.substr(from, in.find(' ', from) - from));
            const std::string out = it != answers.end() ? it->second : "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n";
            for (size_t at = 0; at < out.size();) {
                const ssize_t n = ::send(c, out.data() + at, std::min<size_t>(out.size() - at, 5000), MSG_NOSIGNAL);
                if (n <= 0) break;
                at += size_t(n);
            }
        }
    }
    int fd_ = -1;
    std::thread thread_;
};

std::string ok(const std::string& body) { return "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body; }
std::string path(const std::string& hash) { return "/api/v1/car-packages/" + hash; }
Bytes bytes(const std::string& s) { return Bytes(s.begin(), s.end()); }
std::string hash_of(const std::string& s) { return gt3r::sha256_hex(bytes(s)); }

bool until(const std::function<bool()>& done, int ms = 8000) {
    for (int t = 0; t < ms; t += 2) {
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}

} // namespace

TEST(mod_server_package) {
    std::string whole(300000, 'x');
    for (size_t i = 0; i < whole.size(); ++i) whole[i] = char(i * 7 + i / 251);
    const std::string hash = hash_of(whole), other = hash_of("other"), cut = hash_of(whole + "y"), moved = hash_of("moved");
    Server server;
    server.answers[path(hash)] = ok(whole);
    server.answers[path(other)] = ok("OTHER");                            // not what its name says
    server.answers[path(cut)] = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(whole.size() + 1) + "\r\n\r\n" + whole; // ends early
    server.answers[path(moved)] = "HTTP/1.1 308 Permanent Redirect\r\nLocation: https://example.com/\r\nContent-Length: 0\r\n\r\n";
    server.start();
    using P = net::ServerPackage;
    const auto settled = [](P& p) { return until([&] { return p.state() != P::State::Coming; }); };
    P good(server.address, hash, u32(whole.size()));
    CHECK(settled(good));
    CHECK(good.state() == P::State::Done);
    CHECK(good.received() == whole.size());
    CHECK(good.take() == bytes(whole));
    for (const auto& [name, size] : {std::pair{other, u32(5)}, {cut, u32(whole.size() + 1)}, {moved, u32(5)}, {hash, u32(5)}, {hash_of("none"), u32(5)}}) {
        P bad(server.address, name, size);
        CHECK(settled(bad));
        CHECK(bad.state() == P::State::Failed);
        CHECK(!bad.error().empty());
    }
    const int asked = server.asked;
    for (const auto& [name, size] : {std::pair{std::string("../x"), u32(5)}, {hash, u32(0)}, {hash, u32(33u << 20)}}) {
        P never(server.address, name, size);
        CHECK(never.state() == P::State::Failed);
    }
    CHECK(server.asked == asked);
}

TEST(mod_server_lobby) {
    const std::string on_server = "a car the server has", private_car = "a car only its owner has";
    Server server;
    server.answers[path(hash_of(on_server))] = ok(on_server);
    server.start();
    Session::set_advertise_lan(false);
    Session sa, sb;
    net::Lobby a{sa}, b{sb};
    sa.set_disc({"gt4", "another game"}), sb.set_disc({"gt4", "another game"});
    std::string error;
    CHECK(test::on_free_port([&](u16 port) { return sa.host(port, "One", "", 0, &error); }));
    a.begin("One");
    CHECK(sb.join("127.0.0.1:" + std::to_string(sa.port()), "Two", "", 0, &error));
    b.begin("Two");
    std::map<std::string, std::string> came; // a label -> its package
    b.server = server.address;
    b.wants_package = [&](const net::CarChoice& c) { return !came.count(c.label); };
    b.on_package = [&](const std::string& hash, Bytes blob, const net::CarChoice& c, const std::string&) -> std::string {
        came[c.label] = std::string(blob.begin(), blob.end());
        return hash == hash_of(came[c.label]) ? "" : "another file";
    };
    const auto drive = [&](const std::string& label, const std::string& package) {
        a.change([&](net::Member& m) {
            m.choice.emplace();
            m.choice->label = label, m.choice->package = hash_of(package), m.choice->package_size = u32(package.size()), m.choice->donor = "nsx_r_02";
        });
        return until([&] {
            a.poll(), b.poll();
            return came.count(label) != 0;
        });
    };
    CHECK(drive("public_car", on_server)); // (its owner offers nothing: it can only be the server's)
    CHECK(came["public_car"] == on_server);
    sa.offer_package(hash_of(private_car), bytes(private_car));
    CHECK(drive("private_car", private_car));
    CHECK(came["private_car"] == private_car);
    CHECK(server.asked == 2);
    b.end(), a.end();
}

#endif
