#include "gt4r/net/lobby.h"

#include "gt4r/net/identity.h"

#include "base/log.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace gt4r::net {

namespace {

constexpr u8 kRecordVersion = 1;
constexpr size_t kMaxRecord = 1024; // (Session::set_car_info's limit)
const Member kNobody{};

} // namespace

std::string limits_problem(const CarBuilder& builder, const CarChoice& c, const LobbyLimits& limits, float unit, const std::string& unit_name) {
    if (c.garage && !limits.garage_cars) return "this race is for cars as sold";
    if (const std::string why = builder.problem(c); !why.empty()) return why;
    if (limits.max_power) {
        const int ps = builder.power(c);
        auto text = [&](int v) { return std::to_string(int(float(v) * unit)) + " " + unit_name; };
        if (ps > int(limits.max_power)) return "the car has " + text(ps) + ": the host's limit is " + text(limits.max_power);
    }
    if ((limits.tires & kAllTires) != kAllTires) {
        for (int k : builder.tires(c))
            if (k >= 0 && !((limits.tires >> k) & 1)) return "the host does not allow its tires";
    }
    return {};
}

bool Member::operator==(const Member& o) const {
    return encode_member(*this, true) == encode_member(o, true);
}

Bytes encode_member(const Member& m, bool host) {
    gt3r::net::Writer w;
    w.u8_(kRecordVersion);
    for (const std::string* s : {&m.account, &m.style, &m.target, &m.course, &m.car}) w.str(s->substr(0, 0x3F));
    w.u8_(m.paint);
    w.u8_(u8(m.sequence)), w.u8_(u8(m.client_count)), w.u32_(m.time), w.u8_(u8(m.ready_to_race));
    for (u32 v : m.entry) w.u32_(v);
    w.u16_(m.sync), w.u16_(m.ended);
    w.u8_(u8((host ? 1 : 0) | (m.choice ? 2 : 0) | (m.closed ? 4 : 0)));
    if (host) {
        w.u16_(m.round);
        w.u8_(u8(m.rules.laps)), w.u8_(m.rules.tire_wear ? 1 : 0), w.u8_(u8(m.rules.handicap)), w.u8_(u8(m.rules.boost)), w.u8_(u8(m.rules.penalty)),
            w.u8_(u8(m.rules.heavy)), w.u16_(u16(m.rules.ghost_ping_ms));
        w.u16_(m.limits.max_power), w.u8_(u8((m.limits.garage_cars ? 1 : 0) | (m.limits.any_car ? 2 : 0)));
    }
    if (m.choice) write_choice(w, *m.choice);
    // The Spec II disc after the car, before the rest: u8 'S', u8 the disc.
    if (m.disc != SpecIIDisc::None) w.u8_('S'), w.u8_(u8(m.disc));
    // The host's tire rule after the rest (a reader that knows none stops before it): u8 'T', u16 the kinds allowed.
    if (host && m.limits.tires != kAllTires) w.u8_('T'), w.u16_(m.limits.tires);
    // Preserve the existing host record byte-for-byte at the default cap. Older builds read the
    // end of the record as-is; only a non-default cap needs the optional extension.
    const int player_limit = std::clamp(m.player_limit, 2, kMaxLobbyPlayers);
    if (host && player_limit != kMaxLobbyPlayers) w.u8_('P'), w.u8_(u8(player_limit));
    return w.data;
}

std::optional<Member> decode_member(ByteSpan data) {
    gt3r::net::Reader r(data);
    if (r.u8_() != kRecordVersion) return std::nullopt;
    Member m;
    for (std::string* s : {&m.account, &m.style, &m.target, &m.course, &m.car}) {
        *s = r.str();
        if (s->size() >= 0x40) return std::nullopt;
    }
    m.paint = r.u8_();
    m.sequence = r.u8_(), m.client_count = r.u8_(), m.time = r.u32_(), m.ready_to_race = r.u8_();
    for (u32& v : m.entry) v = r.u32_();
    m.sync = r.u16_(), m.ended = r.u16_();
    const u8 flags = r.u8_();
    m.closed = flags & 4;
    if (flags & 1) {
        m.round = r.u16_();
        m.rules.laps = std::clamp<int>(r.u8_(), 1, 99), m.rules.tire_wear = r.u8_() != 0;
        m.rules.handicap = gt3r::s8(r.u8_()), m.rules.boost = r.u8_(), m.rules.penalty = r.u8_(), m.rules.heavy = r.u8_(), m.rules.ghost_ping_ms = r.u16_();
        m.limits.max_power = r.u16_();
        const u8 l = r.u8_();
        m.limits.garage_cars = l & 1, m.limits.any_car = l & 2;
    }
    u8 next = 0;
    if (flags & 2) {
        CarChoice c;
        if (!read_choice(r, c, &next)) return std::nullopt;
        m.choice = c;
    } else if (r.ok() && r.remaining() > 0) {
        next = r.u8_();
    }
    if (next == 'S') {
        const u8 disc = r.u8_();
        m.disc = disc <= u8(SpecIIDisc::PspCars) ? SpecIIDisc(disc) : SpecIIDisc::None;
        next = r.ok() && r.remaining() ? r.u8_() : 0;
    }
    if (next == 'T' && (flags & 1)) {
        m.limits.tires = u16(r.u16_() & kAllTires);
        next = r.remaining() ? r.u8_() : 0;
    }
    if (next == 'P' && (flags & 1)) m.player_limit = std::clamp<int>(r.u8_(), 2, kMaxLobbyPlayers);
    if (!r.ok()) return std::nullopt;
    return m;
}

Lobby::Lobby() : Lobby(gt3r::net::online()) {}
Lobby::Lobby(gt3r::net::Session& session) : session_(session) {}

Lobby& lobby() {
    static Lobby l;
    return l;
}

void Lobby::begin(const std::string& account) {
    mine_ = Member{};
    mine_.account = account, mine_.disc = our_disc;
    members_.clear(), seen_.clear(), problems_.clear(), packages_.clear(), from_server_.clear();
    next_round_ = 0;
    wanted_.reset(), race_.reset();
    error_.clear();
    closed_ = alone_ = racing_ = loading_ = false;
    begun_ = true;
    ++version_;
    publish();
}

void Lobby::end() {
    if (session_.active()) session_.close();
    members_.clear(), seen_.clear(), from_server_.clear();
    wanted_.reset(), race_.reset();
    begun_ = closed_ = alone_ = racing_ = loading_ = false;
    mine_ = Member{};
}

void Lobby::publish() {
    if (!active() || !begun_) return;
    const Bytes b = encode_member(mine_, session_.is_host());
    if (b.size() > kMaxRecord) return;
    const u8 id = u8(session_.my_id());
    if (const auto it = seen_.find(id); it != seen_.end() && it->second == b) return;
    seen_[id] = b;
    members_[id] = mine_;
    session_.set_car_info(b);
    ++version_;
}

void Lobby::change(const std::function<void(Member&)>& f) {
    f(mine_);
    if (mine_.choice && describe_car) describe_car(*mine_.choice);
    publish();
}

void Lobby::set_cpu_cars(std::vector<CarChoice> cars) {
    if (!host()) return;
    if (cars.size() > size_t(gt3r::net::kMaxCpuCars)) cars.resize(size_t(gt3r::net::kMaxCpuCars));
    cpu_cars_ = std::move(cars);
    gt3r::net::Settings settings = session_.settings();
    settings.cpu.clear();
    settings.cpu.reserve(cpu_cars_.size());
    for (size_t i = 0; i < cpu_cars_.size(); ++i) {
        const CarChoice& choice = cpu_cars_[i];
        gt3r::net::Settings::CpuCar cpu;
        cpu.paint = choice.paint;
        settings.cpu.push_back(cpu);
        Member member;
        member.account = "CPU " + std::to_string(i + 1);
        member.choice = choice;
        session_.set_cpu_car_info(int(i), encode_member(member, false));
    }
    settings.cpu_place = 0;
    session_.set_settings(settings);
}

// The mod cars of others this disc lacks: their packages asked of the mod server, else of their owners, once each.
void Lobby::fetch_packages() {
    if (!wants_package || !on_package) return;
    for (const auto& [id, m] : members_) {
        if (int(id) == session_.my_id() || !m.choice || m.choice->package.empty() || packages_.count(m.choice->package)) continue;
        if (!wants_package(*m.choice)) continue;
        packages_[m.choice->package] = "";
        if (server.empty()) session_.request_package(m.choice->package, id);
        else from_server_[m.choice->package] = std::make_unique<ServerPackage>(server, m.choice->package, m.choice->package_size);
    }
}

void Lobby::take_from_server() {
    for (auto it = from_server_.begin(); it != from_server_.end();) {
        if (it->second->state() == ServerPackage::State::Coming) {
            ++it;
            continue;
        }
        const std::string hash = it->first;
        const std::unique_ptr<ServerPackage> p = std::move(it->second);
        it = from_server_.erase(it);
        if (p->state() == ServerPackage::State::Done) {
            LOG_INFO("Online: package %s came from %s", hash.c_str(), server.c_str());
            package_came(hash, p->take());
            continue;
        }
        LOG_INFO("Online: package %s not from %s (%s): asked of its owner", hash.c_str(), server.c_str(), p->error().c_str());
        const auto owner = std::find_if(members_.begin(), members_.end(), [&](const auto& m) {
            return int(m.first) != session_.my_id() && m.second.choice && m.second.choice->package == hash;
        });
        if (owner != members_.end()) session_.request_package(hash, owner->first);
        else packages_.erase(hash); // (nobody drives it any more: asked for anew when someone does)
    }
}

void Lobby::package_came(const std::string& hash, Bytes blob) {
    problems_.clear();
    ++version_;
    for (const auto& [id, m] : members_)
        if (int(id) != session_.my_id() && m.choice && m.choice->package == hash) {
            const gt3r::net::Player* p = session_.player(id);
            // (a copy: what is installed may set the lobby's functions, and the record with them, anew)
            const CarChoice car = *m.choice;
            const std::string from = m.account.empty() && p ? p->name : m.account;
            packages_[hash] = on_package ? on_package(hash, std::move(blob), car, from) : "";
            return;
        }
    packages_.erase(hash);
}

void Lobby::poll() {
    if (!begun_ || racing_) return;
    if (session_.active()) session_.poll();
    while (const std::optional<gt3r::net::Event> e = session_.next_event()) on_event(*e);
    if (!session_.active()) {
        if (!closed_) closed_ = true;
        return;
    }
    publish(); // (a guest's record goes out once the host accepted it)
    refresh();
    // A guest enters the barrier as it joins, before the host's record (its round) has come: joining a session past its
    // first race, it takes the host's round once that record is here, or the host would wait for it forever.
    if (!host() && heard(0) && mine_.sync > 0 && mine_.sync < round()) change([r = round()](Member& m) { m.sync = r; });
    fetch_packages();
    if (!loading_) take_from_server();
    if (!host()) return;
    // The host: no more players than the pages hold, none while the menus of this round are over.
    while (count() > host_member().player_limit) {
        const u8 id = session_.players().back().id;
        session_.kick(id, "the host's player limit is full");
        if (session_.players().size() && session_.players().back().id == id) break; // (goes with its connection)
    }
    if (count() >= 2) alone_ = false;
    else if (mine_.sequence >= 3 && session_.in_lobby() && mine_.sync >= 1) alone_ = true;
    if (wanted_ && !loading_ && session_.in_lobby() && waiting_for().empty()) {
        gt3r::net::Settings s = session_.settings();
        s.course = *wanted_, s.laps = mine_.rules.laps, s.tire_wear = mine_.rules.tire_wear, s.ghost_ping_ms = u16(mine_.rules.ghost_ping_ms);
        session_.set_settings(s);
        session_.load();
        loading_ = true;
    }
}

void Lobby::refresh() {
    for (const gt3r::net::Player& p : session_.players()) {
        if (int(p.id) == session_.my_id()) continue;
        const Bytes* info = session_.car_info(p.id);
        if (!info || seen_[p.id] == *info) continue;
        seen_[p.id] = *info;
        if (std::optional<Member> m = decode_member(*info)) members_[p.id] = std::move(*m);
        else members_.erase(p.id);
        ++version_;
    }
}

void Lobby::on_event(const gt3r::net::Event& e) {
    using K = gt3r::net::Event::Kind;
    switch (e.kind) {
    case K::Joined:
        ++version_;
        publish();
        break;
    case K::Rejected:
    case K::Disconnected:
        error_ = refusal_text(e.text.empty() ? std::string("The connection was lost.") : e.text, session_.update_required().has_value());
        closed_ = true;
        break;
    case K::Roster: {
        // Players gone: their records too.
        for (auto it = members_.begin(); it != members_.end();) {
            if (session_.player(it->first)) ++it;
            else seen_.erase(it->first), it = members_.erase(it);
        }
        ++version_;
        break;
    }
    case K::Queue: // the relay has no free links: still in the lobby
        error_ = refusal_text(e.text, session_.update_required().has_value());
        loading_ = false;
        break;
    case K::Load: {
        refresh();
        OnlineRace race;
        race.course = e.course;
        race.rules = host_member().rules;
        race.round = round();
        if (e.laps > 0) race.rules.laps = e.laps;
        for (u8 id : e.grid) {
            if (gt3r::net::is_cpu_id(id)) {
                const int index = int(id - gt3r::net::kCpuId);
                const Bytes* info = session_.car_info(id);
                const std::optional<Member> member = info ? decode_member(*info) : std::nullopt;
                if (!member || !member->choice) {
                    LOG_WARN("Online: CPU car %d has no car", index + 1);
                    continue;
                }
                const CarChoice& choice = *member->choice;
                RaceCar car;
                car.id = id;
                car.player = "CPU " + std::to_string(index + 1);
                car.label = choice.label, car.paint = choice.paint;
                if (choice.garage) car.condition = choice.condition, car.equipment = choice.equipment;
                if (build_car) car.equipment = build_car(choice, race.course);
                car.automatic = choice.automatic, car.asm_on = choice.asm_on, car.tcs_on = choice.tcs_on;
                car.wheel_aid = choice.wheel_aid, car.driver = choice.driver, car.digest = choice.digest;
                car.cpu = true, car.local_cpu = session_.is_host();
                race.cars.push_back(std::move(car));
                continue;
            }
            const auto it = members_.find(id);
            if (it == members_.end() || !it->second.choice) {
                LOG_WARN("Online: player %u has no car", unsigned(id));
                continue;
            }
            const CarChoice& c = *it->second.choice;
            RaceCar car;
            car.id = id;
            for (int i = 0; i < count(); ++i)
                if (id_of(i) == id) car.player = name(i);
            car.label = c.label, car.paint = c.paint;
            if (c.garage) car.condition = c.condition, car.equipment = c.equipment;
            if (build_car) car.equipment = build_car(c, race.course);
            car.automatic = c.automatic, car.asm_on = c.asm_on, car.tcs_on = c.tcs_on, car.wheel_aid = c.wheel_aid, car.driver = c.driver;
            car.digest = c.digest;
            if (int(id) == session_.my_id()) race.ours = int(race.cars.size());
            race.cars.push_back(std::move(car));
        }
        race_ = std::move(race);
        break;
    }
    case K::PackageDone:
    case K::PackageFailed: {
        if (e.kind == K::PackageFailed) packages_[e.text] = "its files did not come: " + e.course;
        else if (std::optional<Bytes> blob = session_.take_package(e.text)) package_came(e.text, std::move(*blob));
        problems_.clear();
        ++version_;
        break;
    }
    case K::Lobby: // (the host went back before our race began)
        loading_ = false;
        race_.reset();
        break;
    default: break;
    }
    if (observe) observe(e);
}

std::string Lobby::take_error() { return std::exchange(error_, {}); }

int Lobby::my_index() const {
    const auto& p = session_.players();
    for (size_t i = 0; i < p.size(); ++i)
        if (int(p[i].id) == session_.my_id()) return int(i);
    return 0;
}

u8 Lobby::id_of(int index) const {
    const auto& p = session_.players();
    return index >= 0 && size_t(index) < p.size() ? p[size_t(index)].id : u8(0xFF);
}

const Member& Lobby::member(int index) const {
    const auto it = members_.find(id_of(index));
    return it == members_.end() ? kNobody : it->second;
}

std::string Lobby::name(int index) const {
    auto own = [this](int i) {
        const Member& m = member(i);
        if (!m.account.empty()) return m.account;
        const gt3r::net::Player* p = session_.player(id_of(i));
        return p ? p->name : std::string();
    };
    // (two players of one name: the second "Player1 (2)")
    const std::string name = own(index);
    int same = 1;
    for (int i = 0; i < index; ++i) same += own(i) == name;
    return same > 1 ? name + " (" + std::to_string(same) + ")" : name;
}

bool Lobby::changed() { return std::exchange(version_seen_, version_) != version_; }

u32 Lobby::game_time() const { return active() ? u32(std::llround(std::fmod(session_.now() + session_.clock_offset_ms(), 4294967296.0))) : 0; }

bool Lobby::all_connected() const {
    u32 time = 0;
    int wanted = 0;
    for (int i = 0; i < count(); ++i) {
        const u8 id = id_of(i);
        if (!members_.count(id)) return false; // (0x1F74B4: a record not there yet)
        time = std::max(time, member(i).time), wanted = std::max(wanted, member(i).client_count);
    }
    return wanted > 0 && wanted <= count() && s32(game_time() - time) > 0;
}

int Lobby::style_count(const std::string& style) const {
    int n = 0;
    for (int i = 0; i < count(); ++i) n += member(i).style == style;
    return n;
}

bool Lobby::menus_ended() const {
    for (int i = 0; i < count(); ++i)
        if (member(i).ended && member(i).ended == round()) return true;
    return false;
}

void Lobby::enter_sync() {
    wanted_.reset();
    loading_ = false;
    const u16 entered = std::max(round(), next_round_);
    change([entered](Member& m) {
        m.sync = entered;
        m.sequence = std::min(m.sequence, 2);
        m.ready_to_race = 0;
        m.choice.reset();
    });
}

bool Lobby::synced() const {
    if (!active()) return true; // (0x1F75D4: an error answers yes)
    for (int i = 0; i < count(); ++i) {
        // (a player who is still on the way in, its record not here or its menus not begun, holds nobody)
        if (member(i).sync < mine_.sync && member(i).sync > 0) return false;
    }
    return true;
}

bool Lobby::heard(int index) const { return members_.count(id_of(index)) != 0; }

bool Lobby::discs_mixed() const {
    bool plain = mine_.disc == SpecIIDisc::Plain, patched = mine_.disc == SpecIIDisc::PspCars;
    for (int i = 0; i < count(); ++i) {
        const SpecIIDisc d = member(i).disc;
        plain = plain || d == SpecIIDisc::Plain, patched = patched || d == SpecIIDisc::PspCars;
    }
    return plain && patched;
}

std::string Lobby::patch_problem(const std::string& label) const {
    if (!psp_patch_car(label) || !discs_mixed()) return {};
    return "only when every player has the PSP cars patch";
}

std::string Lobby::cpu_problem() const {
    for (size_t i = 0; i < cpu_cars_.size(); ++i)
        if (const std::string why = patch_problem(cpu_cars_[i].label); !why.empty()) return "CPU " + std::to_string(i + 1) + "'s car: " + why;
    return {};
}

std::string Lobby::car_problem(int index) {
    const Member& m = member(index);
    if (!m.choice) return {};
    if (std::string why = patch_problem(m.choice->label); !why.empty()) return why;
    if (!check_car) return {};
    if (!(problems_for_ == host_member().limits)) problems_.clear(), problems_for_ = host_member().limits;
    if (const auto p = packages_.find(m.choice->package); !m.choice->package.empty() && p != packages_.end()) {
        if (!p->second.empty()) return p->second;
        const auto coming = [](u32 received, u32 total) {
            return "its files are on their way (" + std::to_string(received / 1024) + " of " + std::to_string(std::max<u32>(total, 1) / 1024) + " KB)";
        };
        if (const auto s = from_server_.find(p->first); s != from_server_.end()) return coming(s->second->received(), m.choice->package_size);
        if (const gt3r::net::Session::Download* d = session_.download(p->first); d && !d->done) return coming(d->received, d->total);
    }
    gt3r::net::Writer w;
    write_choice(w, *m.choice);
    const auto it = problems_.find(w.data);
    if (it != problems_.end()) return it->second;
    if (problems_.size() > 64) problems_.clear();
    return problems_[w.data] = check_car(*m.choice, host_member().limits);
}

std::string Lobby::waiting_for() {
    if (!active()) return "the connection";
    if (count() < 2) return "another player";
    for (int i = 0; i < count(); ++i) {
        const Member& m = member(i);
        if (m.sequence < 8 || !m.choice || m.sync != round()) return name(i);
        if (const std::string why = car_problem(i); !why.empty()) return name(i) + ": " + why;
    }
    return cpu_problem();
}

std::optional<OnlineRace> Lobby::take_race() {
    if (!race_) return std::nullopt;
    racing_ = true;
    next_round_ = u16(round() + 1);
    return std::exchange(race_, std::nullopt);
}

void Lobby::end_race() {
    racing_ = false, loading_ = false;
    wanted_.reset(), race_.reset();
    if (!session_.active()) {
        closed_ = true;
        return;
    }
    if (host()) {
        if (!session_.in_lobby()) session_.lobby();
        change([](Member& m) {
            if (++m.round == 0) m.round = 1;
        });
    }
}

} // namespace gt4r::net
