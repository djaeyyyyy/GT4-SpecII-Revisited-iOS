#include "gt4r/net/net_field.h"

#include "gt4r/sim/ai/pit_tire_change.h"

#include <algorithm>
#include <cmath>

namespace gt4r::net {

namespace {

constexpr s64 kHitWait = 150;           // 0.05 s
constexpr s64 kContactWindow = 600;     // 0.2 s: our own contact this recent makes theirs a duplicate
constexpr s64 kStartGhost = 3 * 3000;   // the cars do not touch in the race's first three seconds
constexpr s64 kShove = 3000;            // a contact this recent explains a jump in speed
constexpr double kLapped = 0.9;         // of a lap apart: one is lapping the other
constexpr float kMostImpulse = 60000;   // N s: more than any hit between two cars gives

} // namespace

NetField::NetField(sim::Session& race, std::vector<CarInfo> cars, size_t ours) : race_(&race), ours_(ours) {
    cars_.resize(cars.size());
    history_.resize(cars.size());
    for (size_t i = 0; i < cars.size(); ++i) {
        cars_[i].info = std::move(cars[i]);
        if (i == ours_ || cars_[i].info.local) continue;
        race_->set_posed(i, true);
        cars_[i].remote.attach(race_->solo(i));
        cars_[i].check.set_car(cars_[i].info.top_speed > 0 ? cars_[i].info.top_speed : 150.0f);
    }
    update_ghosts(-1);
}

int NetField::index_of(u8 id) const {
    for (size_t i = 0; i < cars_.size(); ++i)
        if (cars_[i].info.id == id) return int(i);
    return -1;
}

void NetField::before_step(s64 clock) {
    update_ghosts(clock);
    apply_hits(clock);
    for (size_t i = 0; i < cars_.size(); ++i) {
        Car& c = cars_[i];
        if ((i == ours_ || c.info.local) || c.gone) continue;
        c.remote.set_surroundings(race_->slipstream(i), race_->line_heading(i), race_->line_mode(i), race_->record(i).time_scale);
        if (const sim::Session* s = c.remote.predict(clock + kClockPerStep)) {
            race_->pose(i, *s);
            race_->set_shown(i, c.remote.shown(clock + kClockPerStep));
        }
        race_->set_ghost(i, c.ghost);
    }
}

void NetField::after_step(s64 clock) {
    hits_.clear();
    for (const sim::Session::CarContact& k : race_->car_contacts()) {
        if (k.struck < 0 || k.striker < 0 || size_t(k.struck) >= cars_.size() || size_t(k.striker) >= cars_.size()) continue;
        const bool struck = size_t(k.struck) == ours_ || cars_[size_t(k.struck)].info.local;
        const bool striker = size_t(k.striker) == ours_ || cars_[size_t(k.striker)].info.local;
        if (struck == striker) continue;
        const size_t from = size_t(struck ? k.struck : k.striker);
        const size_t other = size_t(struck ? k.striker : k.struck);
        if (other >= cars_.size()) continue;
        cars_[other].contact = clock;
        const float sign = struck ? -1.0f : 1.0f; // (the impulse the other car took)
        hits_.push_back({from, other, {history_[from].tick + 1, k.x, k.z, sign * k.jx, sign * k.jz}});
        ++hits_sent_;
    }
}

CarSnapshot NetField::state(const race::CarInput& input, s64 clock, int laps) {
    const size_t car = ours_;
    History& h = history_[car];
    std::copy_backward(h.inputs, h.inputs + gt3r::net::kInputHistory - 1, h.inputs + gt3r::net::kInputHistory);
    const gt3r::sim::exact::Car& rec = race_->record(ours_);
    if (rec.control != 0) { // (the computer drives it: what he did with the pedals)
        race::CarInput c;
        c.computer = true, c.throttle = rec.throttle_pedal.host(), c.brake = rec.brake_pedal.host(), c.reverse = rec.reverse_req != 0;
        h.inputs[0] = pad_input(c);
    } else h.inputs[0] = pad_input(input);
    h.input_count = std::min(h.input_count + 1, gt3r::net::kInputHistory);
    return state(car, clock, laps);
}

CarSnapshot NetField::state(size_t car, s64 clock, int laps) {
    if (car >= cars_.size()) return {};
    History& h = history_[car];
    if (car != ours_) {
        std::copy_backward(h.inputs, h.inputs + gt3r::net::kInputHistory - 1, h.inputs + gt3r::net::kInputHistory);
        const gt3r::sim::exact::Car& rec = race_->record(car);
        race::CarInput c;
        c.computer = true, c.throttle = rec.throttle_pedal.host(), c.brake = rec.brake_pedal.host(), c.reverse = rec.reverse_req != 0;
        h.inputs[0] = pad_input(c);
        h.input_count = std::min(h.input_count + 1, gt3r::net::kInputHistory);
    }
    const CarInfo& me = cars_[car].info;
    CarSnapshot s = make_snapshot(*race_, car, car_entry(*race_, car, me.asm_on, me.tcs_on), ++h.tick, s32(clock), laps, h.inputs, h.input_count);
    s.player = me.id;
    // Put somewhere else than its own motion took it (a pit stop's box, 0x363560): no teleport to the others' checks.
    const Vec3 at{s.state.position.x, s.state.position.y, s.state.position.z}, v{s.state.velocity.x, s.state.velocity.y, s.state.velocity.z};
    if (h.placed && std::hypot(at.x - h.place.x - h.velocity.x / 60, at.z - h.place.z - h.velocity.z / 60) > 3.0f) h.respawn = 30;
    h.placed = true, h.place = at, h.velocity = v;
    s.respawned = h.respawn > 0;
    if (h.respawn > 0) --h.respawn;
    return s;
}

void NetField::receive(size_t car, CarSnapshot s, s64 clock) {
    if (car >= cars_.size() || car == ours_ || cars_[car].info.local || cars_[car].gone) return;
    Car& c = cars_[car];
    if (c.remote.has() && s.tick <= c.remote.latest().tick) return;
    if (!sane(s, race_->spec(car).gears())) return;
    complete_snapshot(s);
    c.remote.receive(s, clock);
    const bool contact = c.contact > clock - kShove || c.reported > clock - kShove;
    auto report = [&](std::optional<gt3r::race::Plausibility::Flag> f) {
        if (f) flags_.push_back({car, f->kind, f->value});
    };
    report(c.check.on_state(s, contact));
    report(c.check.on_prediction_error(c.remote.last_error(), c.remote.last_horizon(), contact));
}

void NetField::add_service(size_t car, const std::vector<ServiceEvent>& events, s64 clock) {
    if (car >= cars_.size() || car == ours_ || cars_[car].info.local || cars_[car].gone) return;
    cars_[car].remote.add_service(events, clock);
}

void NetField::set_tire_change(const std::function<void(sim::Session& solo, RemoteCar& car)>& make) {
    for (size_t i = 0; i < cars_.size(); ++i)
        if (i != ours_ && !cars_[i].info.local && make && cars_[i].remote.car()) make(*cars_[i].remote.car(), cars_[i].remote);
}

std::function<void(sim::Session& solo, RemoteCar& car)> tire_change_on(db::SpecDb& db, const sim::Program& program, sim::FileReader read) {
    return [&db, &program, read = std::move(read)](sim::Session& solo, RemoteCar& car) {
        sim::ai::PitHooks h;
        sim::ai::add_tire_change(h, solo, db, program, read);
        car.set_tire_change([f = h.change_tires](u8 front, u8 rear, u8 axles) { f(0, front, rear, axles); },
                            [f = h.retune_tires](u8 axles) { f(0, axles); });
    };
}

void NetField::take_hit(size_t car, const Hit& hit, s64 clock, size_t target) {
    if (car >= cars_.size() || target >= cars_.size() || car == target || (target != ours_ && !cars_[target].info.local)) return;
    cars_[car].reported = clock;
    if (waiting_.size() < 64) waiting_.push_back({car, target, hit, clock + kHitWait});
}

void NetField::apply_hits(s64 clock) {
    for (size_t k = 0; k < waiting_.size();) {
        const Waiting w = waiting_[k];
        if (w.due > clock) {
            ++k;
            continue;
        }
        waiting_.erase(waiting_.begin() + std::ptrdiff_t(k));
        const Car& c = cars_[w.car];
        const Hit& h = w.hit;
        const Car& target = cars_[w.target];
        if (c.ghost || c.gone || c.contact >= clock - kContactWindow || target.gone || target.finished) continue;
        const float j = std::hypot(h.jx, h.jz);
        if (!(j > 0) || !std::isfinite(j) || !std::isfinite(h.point_x) || !std::isfinite(h.point_z)) continue;
        const Vec3 at = race_->cars()[w.target].position;
        if (std::hypot(h.point_x - at.x, h.point_z - at.z) > 15.0f) continue; // (nowhere near our car)
        const float f = j > kMostImpulse ? kMostImpulse / j : 1.0f;
        // (the arm the point had to our car when it was met: the car has moved on since)
        const Vec3 velocity = history_[w.target].velocity;
        race_->apply_impulse(w.target, h.point_x + velocity.x * float(kHitWait) / 3000.0f, h.point_z + velocity.z * float(kHitWait) / 3000.0f, h.jx * f, h.jz * f);
        ++hits_applied_;
    }
}

void NetField::set_progress(std::span<const double> distance, double lap) {
    for (size_t i = 0; i < cars_.size() && i < distance.size(); ++i)
        cars_[i].lapped = lap > 0 && i != ours_ && std::fabs(distance[i] - distance[ours_]) > lap * kLapped;
}

void NetField::set_link(size_t car, double rtt_ms, int limit_ms) {
    if (car < cars_.size()) cars_[car].late = limit_ms > 0 && rtt_ms > double(limit_ms);
}

void NetField::set_gone(size_t car) {
    if (car >= cars_.size() || car == ours_) return;
    cars_[car].gone = true;
    race_->set_ghost(car, true);
    race_->set_shown(car, {{0, -2000.0f, 0}, 0}); // (out of the picture, its sound with it)
    update_ghosts(0);
}

void NetField::set_finished(size_t car) {
    if (car < cars_.size()) cars_[car].finished = true;
}

void NetField::update_ghosts(s64 clock) {
    for (size_t i = 0; i < cars_.size(); ++i) {
        Car& c = cars_[i];
        if (i == ours_ || c.info.local) { c.ghost = false; race_->set_ghost(i, false); continue; }
        const bool no_state = !c.remote.has();
        c.why = c.gone ? "left the race" : c.finished || cars_[ours_].finished ? "finished" : no_state ? "no state yet" : c.late ? "round trip above the lobby's limit" :
                clock < kStartGhost ? "the start" : c.lapped ? "a lap apart" : "";
        c.ghost = c.why[0] != 0;
        race_->set_ghost(i, c.ghost);
    }
}

std::vector<NetField::Flag> NetField::take_flags() { return std::exchange(flags_, {}); }

void NetField::claim(size_t car, double claimed_s, double observed_s) {
    if (car >= cars_.size() || car == ours_) return;
    if (auto f = cars_[car].check.on_finish(claimed_s, observed_s)) flags_.push_back({car, f->kind, f->value});
}

} // namespace gt4r::net
