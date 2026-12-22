#include "gt4r/sim/ai/tier.h"

#include "gt4r/sim/ai/drivers.h"

namespace gt4r::sim::ai {

using gt3r::ee::F;

namespace {

bool same_name(std::string_view a, std::string_view lower) {
    if (a.size() != lower.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        char c = a[i];
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        if (c != lower[i]) return false;
    }
    return true;
}

// A fixed number in [-1, 1) for a grid index and a salt (an integer hash: the same on every CPU).
F spread_unit(int index, u32 salt) {
    u32 x = u32(index + 1) * 2654435761u ^ salt;
    x ^= x >> 15, x *= 2246822519u, x ^= x >> 13, x *= 3266489917u, x ^= x >> 16;
    return gt3r::ee::int_to_f(gt3r::s32(x & 0xFFFF) - 32768) / F::raw(0x47000000);
}

// Below this speed (m/s) the throttle is not limited: a start from the grid or a pit exit is the program's.
const F kLaunchSpeed = F::raw(0x41000000); // 8
// A pedal this light is the program's rolling brake, not a braking: left as it is.
const F kLightBrake = F::raw(0x3DCCCCCD); // 0.1
// The brake pedal's share above which the throttle is lifted (no overlap).
const F kBrakeOverlap = F::raw(0x3D4CCCCD); // 0.05
// A car at the limit of its tires and still well over its target keeps this much brake (ramped in from 2 to 10 m/s over).
const F kMinBrake = F::raw(0x3E4CCCCD); // 0.2
// The pedal rise limit of an urgent braking (1/s): the full pedal in one 60 Hz step, as the program's planner assumes.
const F kUrgentAttack = F::raw(0x42700000); // 60
// Above this speed (m/s) the brake's proportional range narrows: the same m/s over the target is more metres lost.
const F kRangeSpeed = F::raw(0x41F00000); // 30

} // namespace

AiTier parse_tier(std::string_view name) {
    static constexpr std::string_view names[kAiTiers] = {"exact", "normal", "hard", "aggressive", "pro"};
    for (int i = 0; i < kAiTiers; ++i)
        if (same_name(name, names[i])) return AiTier(i);
    return AiTier::Exact;
}

const char* tier_name(AiTier t) {
    switch (t) {
    case AiTier::Normal: return "normal";
    case AiTier::Hard: return "hard";
    case AiTier::Aggressive: return "aggressive";
    case AiTier::Pro: return "pro";
    default: return "exact";
    }
}

CarClass classify_car(F downforce, bool loose) {
    if (loose) return CarClass::RoadRally;
    // Params::downforce = (downforce_coef[0] + downforce_coef[1]) / weight (units: 1 / (m/s)^2).
    // At 50 m/s (180 km/h), downforce * 2500 is the fractional aero grip gain:
    //   < 0.08 (< 3.2e-5): Road / Rally (minimal aero, softer suspension, longer stopping distance)
    //   >= 0.25 (>= 1.0e-4): High-downforce Prototype / LMP / Formula
    //   in between: GT / Touring
    const F kLowAero(3.2e-5f);
    const F kHighAero(1.0e-4f);
    if (downforce < kLowAero) return CarClass::RoadRally;
    if (downforce < kHighAero) return CarClass::GtTouring;
    return CarClass::Prototype;
}

const TierProfile& profile(AiTier t) {
    // Exact's row is the identity (what a caller reading it for a check sees); tune and shape are never called for it.
    //                 brake  corner  b.spr  c.spr  grip   attack release floor  range  rise  rubber
    static const TierProfile table[kAiTiers] = {
        {F(1.00f), F(1.00f), F(0.00f), F(0.00f), F(1.00f), F(1e6f), F(1e6f), F(1.00f), F(1.0f), F(1e6f), false},
        // Normal: earlier braking, clear corner margin, progressive yet safe pedals.
        {F(0.90f), F(0.92f), F(0.04f), F(0.025f), F(0.86f), F(10.0f), F(8.0f), F(0.60f), F(5.0f), F(1.4f), false},
        // Hard: balanced pace, firm braking bite, clean exit.
        {F(0.96f), F(0.97f), F(0.02f), F(0.015f), F(0.92f), F(14.0f), F(7.0f), F(0.65f), F(4.0f), F(2.0f), false},
        // Aggressive: firm late braking within <= 1.00x GT4 physical limits (max 0.975 * 1.020 = 0.9945).
        {F(0.975f), F(0.980f), F(0.020f), F(0.015f), F(0.94f), F(18.0f), F(9.0f), F(0.70f), F(3.5f), F(2.8f), false},
        // Pro: near the limit without overshooting (max 0.990 * 1.008 = 0.9979), controlled trail, no rubber band.
        {F(0.990f), F(0.995f), F(0.008f), F(0.005f), F(0.96f), F(17.0f), F(5.5f), F(0.60f), F(3.0f), F(2.3f), true},
    };
    const int i = int(t);
    return table[i >= 0 && i < kAiTiers ? i : 0];
}

const ClassProfile& class_profile(CarClass c) {
    //                      brake    corner   thr_rise cushion  follow   divebomb
    static const ClassProfile table[kCarClasses] = {
        // RoadRally: earlier brake margin, wider corner margin, progressive throttle, no reckless divebombs.
        {F(0.95f), F(0.97f), F(0.85f), F(2.5f), F(2.0f), false},
        // GtTouring: balanced door-to-door baseline.
        {F(0.99f), F(0.99f), F(1.00f), F(2.4f), F(1.0f), true},
        // Prototype: high aero braking & cornering confidence, sharper throttle rise, wider high-speed cushion.
        {F(1.00f), F(1.00f), F(1.15f), F(2.8f), F(1.5f), true},
    };
    const int i = int(c);
    return table[i >= 0 && i < kCarClasses ? i : 1];
}

void tune(Params& p, AiTier t, int grid_index) {
    tune(p, t, grid_index, CarClass::GtTouring);
}

void tune(Params& p, AiTier t, int grid_index, CarClass c) {
    if (t == AiTier::Exact) return;
    const TierProfile& pr = profile(t);
    const ClassProfile& cp = class_profile(c);
    const F one(1.0f);
    F bf = pr.brake_scale * cp.brake_scale * (one + pr.brake_spread * spread_unit(grid_index, 0x9E37u));
    F cf = pr.corner_scale * cp.corner_scale * (one + pr.corner_spread * spread_unit(grid_index, 0x85EBu));
    if (one < bf) bf = one;
    if (one < cf) cf = one;
    p.brake = p.brake * bf;
    p.corner_scale = p.corner_scale * cf;
}

void shape(const TierProfile& p, const PedalInput& in, PedalState& st, F& brake, F& throttle) {
    shape(p, class_profile(CarClass::GtTouring), in, st, brake, throttle);
}

void shape(const TierProfile& p, const ClassProfile& c, const PedalInput& in, PedalState& st, F& brake, F& throttle) {
    const F zero, one(1.0f), half(0.5f);

    // The friction circle: what the cornering leaves of the tires' grip for the brake, sqrt(1 - lat^2). The tier's comfort
    // (grip_use) is not taken off the brake: tune() already slows its arcs, and taking both left a car in its own planned
    // corner with almost no brake.
    F lat = in.lateral_use < zero ? -in.lateral_use : in.lateral_use;
    if (one < lat) lat = one;
    F u = lat / p.grip_use;
    if (one < u) u = one;
    const F real = gt3r::ee::sqrt(one - lat * lat);
    const F excess = in.speed - in.target;
    F urgent = (excess - F(2.0f)) / F(8.0f);
    if (urgent < zero) urgent = zero;
    else if (one < urgent) urgent = one;
    const F least = kMinBrake * urgent;
    const F budget = real < least ? least : real;

    // The brake: proportional to the speed over the target (it fades into the apex), within the budget. The proportion is
    // centred on the target (half its range above it): the program plans its braking point for the full pedal, and a pedal
    // that has already faded by the time the car is at the target would arrive over it.
    F want = brake;
    if (kLightBrake < brake) {
        F range = p.brake_range;
        if (kRangeSpeed < in.speed) {
            F k = kRangeSpeed / in.speed;
            if (k < half) k = half;
            range = range * k;
        }
        F ramp = (excess + range * half) / range;
        if (ramp < zero) ramp = zero;
        else if (one < ramp) ramp = one;
        want = brake * (p.brake_floor + (one - p.brake_floor) * ramp);
    }
    // The pedal's slew (the fall is the trail), then the budget at once: a lock is never waited out.
    // The rise limit opens with the overspeed: progressive near the target, immediate at a braking point.
    F hurry = excess / p.brake_range;
    if (hurry < zero) hurry = zero;
    else if (one < hurry) hurry = one;
    const F attack = p.brake_attack + (kUrgentAttack - p.brake_attack) * hurry;
    F out = want;
    const F lo = st.brake - p.brake_release * in.dt, hi = st.brake + attack * in.dt;
    if (out < lo) out = lo;
    if (hi < out) out = hi;
    if (budget < out) out = budget;
    if (out < zero) out = zero;
    st.brake = brake = out;

    // The throttle: off while on the brake, then no faster than the rise (slower while loaded sideways).
    if (kBrakeOverlap < out) throttle = zero;
    if (in.speed < kLaunchSpeed) {
        st.throttle = throttle;
        return;
    }
    const F rise = (p.throttle_rise * c.throttle_rise) * (one - half * u);
    const F cap = st.throttle + rise * in.dt;
    if (cap < throttle) throttle = cap;
    st.throttle = throttle;
}

} // namespace gt4r::sim::ai
