#pragma once

// Opt-in AI difficulty tiers (Phase 1: pace, braking and throttle shaping).
//
// AiTier::Exact (the default) is the program's own driver, bit for bit: nothing here runs. The other tiers only
//  - change a computer driver's Params once, when the driver is set up (tune), and
//  - shape the driver's finished pedal outputs each step (shape), after the program's decision and before the car reads them.
// Both work in the engine's EE arithmetic (gt3r::ee::F), so a tier races the same on every CPU (x86 or ARM64: no host
// float operation is involved), and neither allocates: a tier's whole state is a PedalState per driver.

#include "base/ee_float.h"
#include "gt4r/base/types.h"

#include <string_view>

namespace gt4r::sim::ai {

struct Params;

enum class AiTier : u8 { Exact = 0, Normal, Hard, Aggressive, Pro };

constexpr int kAiTiers = 5;

// Physics-derived car class for AI driving behavior (no hardcoded car names).
enum class CarClass : u8 { RoadRally = 0, GtTouring = 1, Prototype = 2 };

constexpr int kCarClasses = 3;

// "exact", "normal", "hard", "aggressive", "pro" (case-insensitive); anything else: Exact.
AiTier parse_tier(std::string_view name);
const char* tier_name(AiTier t);

// Classify a car from its physical downforce-to-weight ratio (Params::downforce) and surface.
CarClass classify_car(gt3r::ee::F downforce, bool loose);

// What makes a tier. Constants only (built once, read each step).
struct TierProfile {
    using F = gt3r::ee::F;
    F brake_scale;      // x Params::brake (never exceeds 1.00 after spread)
    F corner_scale;     // x Params::corner_scale (never exceeds 1.00 after spread)
    F brake_spread;     // +- share of brake_scale, fixed per driver (grid index)
    F corner_spread;    // +- share of corner_scale, fixed per driver
    F grip_use;         // the lateral share of the grip past which the throttle is eased (0..1)
    F brake_attack;     // pedal rise limit, 1/s
    F brake_release;    // pedal fall limit, 1/s (a low one is a long trail)
    F brake_floor;      // the pedal's share while over the target speed, however little
    F brake_range;      // m/s over the target for the full pedal
    F throttle_rise;    // throttle rise limit, 1/s
    bool no_rubber_band; // the race's rubber band does not act on the field
};

// Per-class physics adjustments (braking margin, corner margin, throttle rise, battle spacing).
struct ClassProfile {
    using F = gt3r::ee::F;
    F brake_scale;      // x tier brake_scale
    F corner_scale;     // x tier corner_scale
    F throttle_rise;    // x tier throttle_rise
    F battle_cushion;   // side-by-side cushion (m)
    F follow_margin;    // extra following distance margin (m)
    bool allow_divebomb; // whether calculated late-brake passes are permitted for Aggressive/Pro
};

const TierProfile& profile(AiTier t);
const ClassProfile& class_profile(CarClass c);

// A driver's Params for the tier, once at set-up. Per-driver spread by grid index (clamped <= 1.00x).
void tune(Params& p, AiTier t, int grid_index);
void tune(Params& p, AiTier t, int grid_index, CarClass c);

// One driver's pedals as last output (the slew limits' memory).
struct PedalState {
    gt3r::ee::F brake, throttle;
};

struct PedalInput {
    using F = gt3r::ee::F;
    F speed;       // m/s, the car's
    F target;      // m/s, the speed the driver aims at (the arc's, or the next braking point's)
    F lateral_use; // the lateral share of the grip with downforce, 0..1 and above (0: straight)
    F dt;          // s
};

// The program's wanted brake and throttle (`brake`, `throttle`, in and out) shaped by the tier and car class.
void shape(const TierProfile& p, const PedalInput& in, PedalState& st, gt3r::ee::F& brake, gt3r::ee::F& throttle);
void shape(const TierProfile& p, const ClassProfile& c, const PedalInput& in, PedalState& st, gt3r::ee::F& brake, gt3r::ee::F& throttle);

} // namespace gt4r::sim::ai
