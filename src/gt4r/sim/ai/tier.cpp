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
// What a car over its comfort in grip may still brake with, at most (0.2).
const F kBudgetFloor = F::raw(0x3EE66666); // 0.45 (prevent starving brake when turning in too fast)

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

const TierProfile& profile(AiTier t) {
    // Exact's row is the identity (what a caller reading it for a check sees); tune and shape are never called for it.
    //                 brake  corner  b.spr  c.spr  grip   attack release floor  range  rise  rubber
    static const TierProfile table[kAiTiers] = {
        {F(1.00f), F(1.00f), F(0.00f), F(0.00f), F(1.00f), F(1e6f), F(1e6f), F(1.00f), F(1.0f), F(1e6f), false},
        // Normal: earlier braking, clear corner margin, progressive yet safe pedals.
        {F(0.90f), F(0.92f), F(0.04f), F(0.025f), F(0.86f), F(10.0f), F(8.0f), F(0.60f), F(5.0f), F(1.4f), false},
        // Hard: balanced pace, firm braking bite, clean exit.
        {F(0.98f), F(0.97f), F(0.025f), F(0.015f), F(0.92f), F(14.0f), F(7.0f), F(0.65f), F(4.0f), F(2.0f), false},
        // Aggressive: slightly later brake without overshooting GT4 racing line limits.
        {F(1.04f), F(1.00f), F(0.04f), F(0.025f), F(0.94f), F(20.0f), F(10.0f), F(0.70f), F(3.5f), F(2.8f), false},
        // Pro: near the limit, controlled trail into the apex, smallest spread, no rubber band.
        {F(1.03f), F(1.00f), F(0.01f), F(0.005f), F(0.96f), F(18.0f), F(5.5f), F(0.60f), F(3.0f), F(2.3f), true},
    };
    const int i = int(t);
    return table[i >= 0 && i < kAiTiers ? i : 0];
}

void tune(Params& p, AiTier t, int grid_index) {
    if (t == AiTier::Exact) return;
    const TierProfile& pr = profile(t);
    const F one(1.0f);
    p.brake = p.brake * (pr.brake_scale * (one + pr.brake_spread * spread_unit(grid_index, 0x9E37u)));
    p.corner_scale = p.corner_scale * (pr.corner_scale * (one + pr.corner_spread * spread_unit(grid_index, 0x85EBu)));
}

void shape(const TierProfile& p, const PedalInput& in, PedalState& st, F& brake, F& throttle) {
    const F zero, one(1.0f), half(0.5f);

    // The friction circle: what the cornering leaves of the grip for the brake. The tier's comfort is the grip it is willing
    // to use (u over grip_use); past it the brake is kept to a light one (kBudgetFloor) so a car over its comfort still
    // sheds speed, but never more than the tires' real circle leaves (a lock is the one thing this must not do).
    F lat = in.lateral_use < zero ? -in.lateral_use : in.lateral_use;
    if (one < lat) lat = one;
    F u = lat / p.grip_use;
    if (one < u) u = one;
    const F comfort = gt3r::ee::sqrt(one - u * u), real = gt3r::ee::sqrt(one - lat * lat);
    // Never choke braking below kBudgetFloor when the car is still meaningfully overspeeding its target.
    const bool overspeed = (in.target + F(2.0f)) < in.speed;
    const F floor_lim = overspeed ? kBudgetFloor : (real < kBudgetFloor ? real : kBudgetFloor);
    const F budget = comfort < floor_lim ? floor_lim : comfort;

    // The brake: proportional to the speed over the target (it fades into the apex), within the budget. The proportion is
    // centred on the target (half its range above it): the program plans its braking point for the full pedal, and a pedal
    // that has already faded by the time the car is at the target would arrive over it.
    F want = brake;
    if (kLightBrake < brake) {
        F ramp = (in.speed - in.target + p.brake_range * half) / p.brake_range;
        if (ramp < zero) ramp = zero;
        else if (one < ramp) ramp = one;
        want = brake * (p.brake_floor + (one - p.brake_floor) * ramp);
    }
    // The pedal's slew (the fall is the trail), then the budget at once: a lock is never waited out.
    F out = want;
    const F lo = st.brake - p.brake_release * in.dt, hi = st.brake + p.brake_attack * in.dt;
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
    const F rise = p.throttle_rise * (one - half * u);
    const F cap = st.throttle + rise * in.dt;
    if (cap < throttle) throttle = cap;
    st.throttle = throttle;
}

} // namespace gt4r::sim::ai
