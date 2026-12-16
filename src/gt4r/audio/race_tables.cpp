#include "gt4r/audio/race_tables.h"

#include "disc/core_image.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>

namespace gt4r::audio {

namespace {

float f32_at(ByteSpan d, size_t o) {
    float f;
    std::memcpy(&f, d.data() + o, 4);
    return f;
}
s16 s16_at(ByteSpan d, size_t o) { return s16(rd16(d, o)); }

// The views' gains: five rows of 24 words in hundredths. The last seven columns have no sound
// and hold 100 in every row, which is what the table is known by.
constexpr size_t kGainRow = 2 * RaceSoundTables::kChannels, kSpare = 7;

bool find_gains(ByteSpan d, RaceSoundTables& t, size_t* where = nullptr) {
    u8 tail[2 * kSpare];
    for (size_t i = 0; i < kSpare; ++i) tail[2 * i] = 100, tail[2 * i + 1] = 0;
    const size_t size = kGainRow * RaceSoundTables::kViews, lead = kGainRow - sizeof tail;
    const u8* const begin = d.data();
    const u8* const end = begin + d.size();
    for (const u8* p = begin;;) {
        p = std::search(p, end, tail, tail + sizeof tail);
        if (p == end) return false;
        const size_t at = size_t(p - begin);
        bool ok = at >= lead && (at - lead) % 2 == 0 && at - lead + size <= d.size();
        for (int v = 1; ok && v < RaceSoundTables::kViews; ++v) ok = std::memcmp(p + kGainRow * size_t(v), tail, sizeof tail) == 0;
        for (size_t k = 0; ok && k < size; k += 2) ok = s16_at(d, at - lead + k) >= 0;
        if (ok) {
            for (int v = 0; v < RaceSoundTables::kViews; ++v)
                for (int c = 0; c < RaceSoundTables::kChannels; ++c)
                    t.gain[size_t(v)][size_t(c)] = float(s16_at(d, at - lead + kGainRow * size_t(v) + 2 * size_t(c))) * 0.01f;
            if (where) *where = at - lead;
            return true;
        }
        ++p;
    }
}

// Spec II's whine gains, from the table's columns by the option (race_tables.h).
void set_whine_gains(RaceSoundTables& t) {
    const auto column = [&t](int view, int c) {
        const size_t i = size_t(view * RaceSoundTables::kChannels + c);
        constexpr size_t n = size_t(RaceSoundTables::kChannels);
        return i < n * size_t(RaceSoundTables::kViews) ? t.gain[i / n][i % n] : 0.0f;
    };
    for (int v = 0; v < RaceSoundTables::kViews; ++v) {
        t.whine_gain[0][size_t(v)] = 0.0f;
        t.whine_gain[1][size_t(v)] = column(v, 19);
        t.whine_gain[2][size_t(v)] = column(v, 11);
        t.whine_gain[3][size_t(v)] = column(v, 25);
    }
}

// Spec II's gains (0x663800): the same five rows of 24 words, but six of the spare columns hold numbers too, so the table
// is known by the 100s of the last two columns, the afterfire's pairs of powers before it and the columns that only the
// camera's own car or an in-car view has.
bool find_afterfire(ByteSpan d, size_t gains, RaceSoundTables& t);
bool find_specii_gains(ByteSpan d, RaceSoundTables& t, size_t* where) {
    constexpr size_t kSize = kGainRow * RaceSoundTables::kViews;
    for (size_t at = 16; at + kSize <= d.size(); at += 4) {
        const auto word = [&](int v, int c) { return s16_at(d, at + kGainRow * size_t(v) + 2 * size_t(c)); };
        if (word(0, 23) != 100 || word(0, 22) != 100) continue;
        bool ok = word(0, 15) == 100 && word(0, 7) > 0;
        for (int v = 0; ok && v < RaceSoundTables::kViews; ++v) {
            ok = word(v, 22) == 100 && word(v, 23) == 100 && word(v, 0) > 0 && word(v, 1) > 0;
            for (int c = 0; ok && c < RaceSoundTables::kChannels; ++c) ok = word(v, c) >= 0 && word(v, c) <= 10000;
            if (v > 0) ok = ok && word(v, 7) == 0 && word(v, 15) == 0;
            if (v == 1 || v == 3) ok = ok && word(v, 2) == 0 && word(v, 3) == 0;
        }
        if (!ok || !find_afterfire(d, at, t)) continue;
        for (int v = 0; v < RaceSoundTables::kViews; ++v)
            for (int c = 0; c < RaceSoundTables::kChannels; ++c) t.gain[size_t(v)][size_t(c)] = float(word(v, c)) * 0.01f;
        set_whine_gains(t);
        *where = at;
        return true;
    }
    return false;
}

// Prologue's views' gains (its 0x3B3978 reads them): five rows of sixteen floats, one per
// channel, with 1.0 in the last column of every row, the in-car rush (column 7) only from the
// car's own in-car view, and the turbo's two (columns 2, 3) silent from the other cars' views.
bool find_float_gains(ByteSpan d, RaceSoundTables& t) {
    constexpr size_t kRow = 4 * 16, kSize = kRow * RaceSoundTables::kViews;
    for (size_t at = 0; at + kSize <= d.size(); at += 4) {
        if (f32_at(d, at + 15 * 4) != 1.0f) continue;
        bool ok = true;
        for (size_t k = 0; ok && k < 16 * size_t(RaceSoundTables::kViews); ++k) {
            const float f = f32_at(d, at + 4 * k);
            ok = std::isfinite(f) && f >= 0.0f && f <= 100.0f && (k % 16 != 15 || f == 1.0f);
        }
        for (int v = 1; ok && v < RaceSoundTables::kViews; ++v) ok = f32_at(d, at + kRow * size_t(v) + 7 * 4) == 0.0f;
        for (int v : {1, 3}) ok = ok && f32_at(d, at + kRow * size_t(v) + 2 * 4) == 0.0f && f32_at(d, at + kRow * size_t(v) + 3 * 4) == 0.0f;
        ok = ok && f32_at(d, at + 7 * 4) > 0.0f && f32_at(d, at) > 0.0f;
        if (!ok) continue;
        for (int v = 0; v < RaceSoundTables::kViews; ++v)
            for (int c = 0; c < 16; ++c) t.gain[size_t(v)][size_t(c)] = f32_at(d, at + kRow * size_t(v) + 4 * size_t(c));
        return true;
    }
    return false;
}

// The microphones: for each output mode three pairs of floats (slope, reach). The engine's pair
// is the same in every mode and every reach is the same distance.
// The afterfire's table: right before the views' gains, eight pairs of powers (x 10 PS), each
// pair rising.
bool find_afterfire(ByteSpan d, size_t gains, RaceSoundTables& t) {
    if (gains < t.afterfire.size()) return false;
    const u8* p = d.data() + gains - t.afterfire.size();
    for (size_t k = 0; k < t.afterfire.size(); k += 2)
        if (p[k] == 0 || p[k] >= p[k + 1]) return false;
    std::memcpy(t.afterfire.data(), p, t.afterfire.size());
    return true;
}

bool find_mics(ByteSpan d, RaceSoundTables& t) {
    constexpr size_t kPairs = RaceSoundTables::kMics * RaceSoundTables::kModes, kRow = 8 * RaceSoundTables::kMics;
    const auto slope_ok = [](float f) { return f > 0.001f && f <= 4.0f; };
    const auto reach_ok = [](float f) { return f >= 0.5f && f <= 200.0f; };
    for (size_t at = 0; at + 8 * kPairs <= d.size(); at += 4) {
        if (std::memcmp(d.data() + at, d.data() + at + kRow, 8) != 0 || std::memcmp(d.data() + at, d.data() + at + 2 * kRow, 8) != 0) continue;
        const float slope = f32_at(d, at), reach = f32_at(d, at + 4);
        if (!slope_ok(slope) || !reach_ok(reach)) continue;
        bool ok = true, differ = false;
        for (size_t k = 0; ok && k < kPairs; ++k) {
            const float s = f32_at(d, at + 8 * k);
            ok = slope_ok(s) && std::memcmp(d.data() + at + 8 * k + 4, d.data() + at + 4, 4) == 0;
            differ |= s != slope;
        }
        if (!ok || !differ) continue;
        for (size_t k = 0; k < kPairs; ++k)
            t.mics[k / RaceSoundTables::kMics][k % RaceSoundTables::kMics] = {f32_at(d, at + 8 * k), f32_at(d, at + 8 * k + 4)};
        return true;
    }
    return false;
}

// The block of numbers: 42 bytes after the tire sounds' curve records (0x28 bytes each, each
// starting with an input's number and three counts of four points).
constexpr size_t kRecord = 0x28, kBlock = 0x2A;

bool curve_record(ByteSpan d, size_t at) { return at + kRecord <= d.size() && d[at] <= 1 && d[at + 1] == 4 && d[at + 2] == 4 && d[at + 3] == 4; }

// Where the block keeps its parts. Spec II's program (0x663AF8) has the same numbers with the parts padded apart, a byte
// for the wake between the wind's and the cabin's, and a second wind and cabin set nothing selects (0x21CFC0 gives 0).
struct ParamsLayout {
    size_t roar, wind, cabin, levels, clash, hard, size;
    bool wake; // the wind's byte +7 over 100
};
constexpr ParamsLayout kGt4Params{0x06, 0x0E, 0x16, 0x1C, 0x26, 0x28, kBlock, false};
constexpr ParamsLayout kSpecIIParams{0x08, 0x10, 0x19, 0x30, 0x3A, 0x3C, 0x3E, true};

bool find_params(ByteSpan d, RaceSoundTables& t, const ParamsLayout& l = kGt4Params) {
    for (size_t at = 0; at + kRecord <= d.size(); at += 4) {
        if (!curve_record(d, at) || (at >= kRecord && curve_record(d, at - kRecord))) continue;
        size_t n = 0;
        while (curve_record(d, at + kRecord * n)) ++n;
        if (n < 9 || n > 16) continue;
        const size_t b = at + kRecord * n;
        if (b + l.size > d.size()) continue;
        const u8* p = d.data() + b;
        const u8 *roar = p + l.roar, *wind = p + l.wind, *cabin = p + l.cabin, *levels = p + l.levels;
        // (the wind's and the cabin's speeds and revs rise; the whine's torque is not 0)
        if (p[0x02] == 0 || wind[2] >= wind[3] || wind[4] > wind[5] || cabin[1] >= cabin[2] || roar[3] >= roar[4]) continue;
        RaceSoundTables::Params& o = t.params;
        const float kmh10 = 10.0f / 3.6f; // a byte counts 10 km/h
        const float drag = float(wind[0]) / 10.0f;
        const auto square = [](float v) { return v * v; };
        o.wind_gain = drag * square(float(wind[1]) / 10.0f / 100.0f);
        o.wind_speed_lo = float(wind[2]) * kmh10, o.wind_speed_hi = float(wind[3]) * kmh10;
        o.wind_rpm_lo = float(wind[4]) * 100.0f, o.wind_rpm_hi = float(wind[5]) * 100.0f;
        o.wind_max = float(wind[6]) / 10.0f;
        o.wake = l.wake ? float(wind[7]) / 100.0f : 1.0f;
        o.incar_gain = drag * square(float(cabin[0]) / 10.0f / 100.0f);
        o.incar_speed_lo = float(cabin[1]) * kmh10, o.incar_speed_hi = float(cabin[2]) * kmh10;
        o.incar_pitch_lo = float(cabin[3]) / 100.0f, o.incar_pitch_hi = float(cabin[4]) / 100.0f;
        o.incar_max = float(cabin[5]) / 10.0f;
        o.roar_narrow = float(roar[0]) / 100.0f, o.roar_wide = float(roar[1]) / 100.0f;
        o.roar_gain = float(roar[2]) / 100.0f;
        o.roar_speed_lo = float(roar[3]) * kmh10, o.roar_speed_hi = float(roar[4]) * kmh10;
        o.roar_pitch_lo = float(roar[5]) / 100.0f, o.roar_pitch_hi = float(roar[6]) / 100.0f;
        o.roar_max = float(roar[7]) / 10.0f;
        o.whine_gain_lo = float(p[0x00]) / 100.0f, o.whine_gain_hi = float(p[0x01]) / 100.0f;
        o.whine_torque = float(p[0x02]) * 9.8f; // kgf m
        o.whine_pitch_lo = float(p[0x04]) / 10.0f;
        o.whine_pitch_rate = (float(p[0x03]) / 10.0f - o.whine_pitch_lo) / 1047.1976f; // (over 10,000 turns a minute)
        o.engine_level = float(levels[0]) / 100.0f, o.exhaust_level = float(levels[1]) / 100.0f;
        o.turbine_level = float(levels[2]) / 100.0f, o.blowoff_scale = float(levels[3]) / 10.0f;
        o.clash_scale = float(p[l.clash]) / 100.0f, o.clash_mid = float(p[l.hard]) / 100.0f, o.clash_hard = float(p[l.hard + 1]) / 100.0f;
        return true;
    }
    return false;
}

} // namespace

float RaceSoundTables::afterfire_chance(int kind, bool boosted, float ps) const {
    if (!found_afterfire) return 0;
    const size_t row = 2 * (2 * size_t(std::clamp(kind, 0, 3)) + (boosted ? 1 : 0));
    const float lo = float(afterfire[row]) * 10.0f, hi = float(afterfire[row + 1]) * 10.0f;
    if (ps < lo) return 0;
    if (ps >= hi) return 0.75f;
    return (ps - lo) / (hi - lo) * 0.5f + 0.25f;
}

RaceSoundTables RaceSoundTables::flat() {
    RaceSoundTables t;
    for (auto& row : t.gain) row.fill(1.0f);
    // The two banks at their recorded level with the throttle open (a level of 64).
    t.params.engine_level = t.params.exhaust_level = 64.0f / 127.0f;
    return t;
}

RaceSoundTables RaceSoundTables::specii_baseline() {
    RaceSoundTables t = flat();
    t.specii = true;
    // Spec II v1.10's SCUS_974.36 (0x663800, 0x6F0268, 0x663AF8).
    constexpr s16 kGains[kViews][kChannels] = {
        {650, 700, 400, 1200, 150, 400, 1300, 200, 1000, 100, 600, 350, 400, 320, 700, 100, 155, 900, 1100, 250, 600, 130, 100, 100},
        {350, 470, 0, 0, 40, 30, 20, 0, 50, 30, 300, 50, 400, 160, 700, 0, 0, 480, 780, 0, 50, 30, 100, 100},
        {300, 650, 0, 0, 100, 150, 450, 0, 500, 100, 450, 220, 400, 240, 700, 0, 0, 350, 1200, 130, 250, 100, 100, 100},
        {250, 420, 0, 0, 20, 0, 20, 0, 50, 0, 225, 50, 400, 160, 700, 0, 0, 260, 670, 0, 50, 0, 100, 100},
        {500, 1500, 50, 400, 0, 700, 200, 0, 6000, 30, 600, 500, 800, 120, 1100, 0, 0, 1000, 1850, 0, 6000, 30, 100, 100},
    };
    for (int v = 0; v < kViews; ++v)
        for (int c = 0; c < kChannels; ++c) t.gain[size_t(v)][size_t(c)] = float(kGains[v][c]) * 0.01f;
    set_whine_gains(t);
    t.afterfire = {50, 100, 25, 50, 20, 40, 15, 40, 20, 40, 15, 40, 10, 40, 10, 40};
    t.found_afterfire = true;

    const float reaches[kModes][kMics] = {{9.0f, 9.0f, 9.0f}, {9.0f, 9.0f, 9.0f}, {9.0f, 9.0f, 9.0f}};
    const float slopes[kModes][kMics] = {{0.50f, 0.17f, 0.22f}, {0.50f, 0.10f, 0.22f}, {0.50f, 0.07f, 0.16f}};
    for (int m = 0; m < kModes; ++m)
        for (int n = 0; n < kMics; ++n) t.mics[size_t(m)][size_t(n)] = {slopes[m][n], reaches[m][n]};

    Params& p = t.params;
    p.wind_gain = 0.000343f, p.wind_speed_lo = 33.333f, p.wind_speed_hi = 180.556f;
    p.wind_rpm_lo = 2500.0f, p.wind_rpm_hi = 7500.0f, p.wind_max = 6.0f;
    p.incar_gain = 0.0028f, p.incar_speed_lo = 2.8f, p.incar_speed_hi = 172.2f;
    p.incar_pitch_lo = 0.60f, p.incar_pitch_hi = 1.50f, p.incar_max = 2.8f;
    p.roar_narrow = 0.50f, p.roar_wide = 1.00f, p.roar_gain = 1.0f;
    p.roar_speed_lo = 8.3f, p.roar_speed_hi = 69.4f, p.roar_pitch_lo = 0.50f, p.roar_pitch_hi = 1.00f, p.roar_max = 1.0f;
    p.whine_gain_lo = 0.30f, p.whine_gain_hi = 1.00f, p.whine_torque = 490.0f;
    p.whine_pitch_lo = 0.30f, p.whine_pitch_rate = 0.00306f;
    p.engine_level = p.exhaust_level = 0.10f, p.turbine_level = 0.20f, p.blowoff_scale = 2.50f;
    p.clash_scale = 0.60f, p.clash_mid = 0.30f, p.clash_hard = 0.50f, p.wake = 0.80f;
    return t;
}

RaceSoundTables RaceSoundTables::find(ByteSpan image, bool specii_disc) {
    if (specii_disc) {
        RaceSoundTables t = specii_baseline();
        size_t gains = 0;
        t.found_gains = find_specii_gains(image, t, &gains);
        t.found_mics = find_mics(image, t);
        t.found_params = find_params(image, t, kSpecIIParams);
        return t;
    }
    RaceSoundTables t = flat();
    size_t gains = 0;
    t.found_gains = find_gains(image, t, &gains);
    t.found_afterfire = t.found_gains && find_afterfire(image, gains, t);
    if (!t.found_gains && find_float_gains(image, t)) t.found_gains = true, t.option_level = false, t.layer_adsr1 = LayerPlayer::kPrologueAdsr1, t.prologue = true;
    t.found_mics = find_mics(image, t);
    t.found_params = find_params(image, t);
    return t;
}

RaceSoundTables RaceSoundTables::from_core(ByteSpan core_file, bool specii_disc) {
    try {
        return from_program(gt3r::CoreImage::decode(core_file).program, specii_disc);
    } catch (const std::exception&) {
        return specii_disc ? specii_baseline() : flat();
    }
}

RaceSoundTables RaceSoundTables::from_program(ByteSpan program, bool specii_disc) {
    try {
        return find(program, specii_disc);
    } catch (const std::exception&) {
        return specii_disc ? specii_baseline() : flat();
    }
}

} // namespace gt4r::audio
