#include "mech2/terrain.hpp"
#include "mech2/native_metric.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>

namespace mech2 {

namespace {

std::int32_t s32_le(std::span<const std::uint8_t> data, std::size_t offset) {
    if (offset + 4 > data.size()) throw std::runtime_error("Terrain buffer overrun reading int32");
    std::uint32_t val = static_cast<std::uint32_t>(data[offset]) |
                       (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
                       (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
                       (static_cast<std::uint32_t>(data[offset + 3]) << 24);
    return std::bit_cast<std::int32_t>(val);
}

std::int16_t s16_le(std::span<const std::uint8_t> data, std::size_t offset) {
    if (offset + 2 > data.size()) throw std::runtime_error("Terrain buffer overrun reading int16");
    std::uint16_t val = static_cast<std::uint16_t>(data[offset]) |
                       (static_cast<std::uint16_t>(data[offset + 1]) << 8);
    return std::bit_cast<std::int16_t>(val);
}

bool has_chunk_tag(std::span<const std::uint8_t> data, const char tag[4]) {
    return data.size() >= 8 &&
           data[0] == static_cast<std::uint8_t>(tag[0]) &&
           data[1] == static_cast<std::uint8_t>(tag[1]) &&
           data[2] == static_cast<std::uint8_t>(tag[2]) &&
           data[3] == static_cast<std::uint8_t>(tag[3]);
}

} // namespace

PlanetEnvironment decode_plnt(std::span<const std::uint8_t> data) {
    std::span<const std::uint8_t> payload = data;
    if (has_chunk_tag(payload, "PLNT")) {
        payload = payload.subspan(8);
    }
    if (payload.size() < 72) throw std::runtime_error("PLNT chunk too short");

    PlanetEnvironment env;
    // Offset 0 in payload (piVar5[2] in Ghidra FUN_1003bb70) is gravity fixed-point 16.16
    const auto raw_gravity = s32_le(payload, 0);
    env.gravity = static_cast<float>(raw_gravity) * (1.0f / 65536.0f);

    // Offset 4 is not consumed by the recovered native PLNT dispatcher.
    env.sky_color_index = s32_le(payload, 4);

    // Offset 8: Orbital year length in days (piVar5[4], DAT_1017edf0)
    env.days_per_year = s32_le(payload, 8);

    // Offset 12: day period in seconds (DAT_1017edec), not fog/density.
    env.day_period_seconds = s32_le(payload, 12);
    env.atmospheric_density = static_cast<float>(env.day_period_seconds);

    // Offset 16 is not consumed by the recovered native PLNT dispatcher.
    env.ground_color_index = s32_le(payload, 16);

    // Offset 20: Day rotation period in ticks/ms (piVar5[7])
    env.day_length_ticks = s32_le(payload, 20);

    // Offset 28: Ambient temperature in Celsius (piVar5[9], DAT_1017ee00)
    env.ambient_temperature = static_cast<std::int16_t>(s32_le(payload, 28));

    // Offset 32: Horizon visibility distance in world units (piVar5[10], DAT_101808c0)
    const auto raw_horizon = s32_le(payload, 32);
    if (raw_horizon > 0) {
        env.horizon_distance = static_cast<float>(raw_horizon);
    } else {
        env.horizon_distance = static_cast<float>(s32_le(payload, 8));
    }

    // Offset 36 & 40: Far and near clipping plane distances (piVar5[11] & piVar5[12])
    env.max_clip_distance = static_cast<float>(s32_le(payload, 36));
    env.min_clip_distance = static_cast<float>(s32_le(payload, 40));

    // FUN_1003bb70: DAT_10182504 = (chunk +0x4c == 0), i.e. payload +0x44.
    env.hrzm_band = s32_le(payload, 0x44) == 0;
    env.damage_brightens = s32_le(payload, 0x34) != 0;
    env.effect_lights = s32_le(payload, 0x38) == 0;
    // FUN_1003bb70: a positive chunk dword 13 (payload +44) replaces DAT_101808c4 (0.125) with
    // its 16.16 value, the slope term's projection threshold.
    if (const auto raw_slope = s32_le(payload, 44); raw_slope > 0)
        env.slope_threshold = static_cast<float>(raw_slope) * (1.0f / 65536.0f);

    return env;
}

ClimateEnvironment decode_clim(std::span<const std::uint8_t> data) {
    std::span<const std::uint8_t> payload = data;
    if (has_chunk_tag(payload, "CLIM")) {
        payload = payload.subspan(8);
    }
    if (payload.size() < 6) throw std::runtime_error("CLIM chunk too short");

    ClimateEnvironment env;
    env.climate_type = s32_le(payload, 0);
    // Ghidra line 110: (short)piVar5[3] -> offset 4 in payload (DAT_1017ede8)
    env.ambient_temperature = s16_le(payload, 4);
    if (payload.size() >= 8) {
        env.weather_flags = s16_le(payload, 6);
    }
    return env;
}

SunLight decode_lite(std::span<const std::uint8_t> data) {
    std::span<const std::uint8_t> payload = data;
    if (has_chunk_tag(payload, "LITE")) {
        payload = payload.subspan(8);
    }
    if (payload.size() < 12) throw std::runtime_error("LITE chunk too short");

    SunLight sun;
    // Shipped BWD files store sun direction at payload offsets 8, 12, 16 with leading padding
    if (payload.size() >= 32) {
        sun.dir_x = static_cast<float>(s32_le(payload, 8)) * (1.0f / 65536.0f);
        sun.dir_y = static_cast<float>(s32_le(payload, 12)) * (1.0f / 65536.0f);
        sun.dir_z = static_cast<float>(s32_le(payload, 16)) * (1.0f / 65536.0f);
        if (payload.size() >= 22) {
            sun.raw_ambient = s16_le(payload, 20);
            sun.ambient_intensity = static_cast<float>(sun.raw_ambient) / 256.0f;
        }
        if (payload.size() >= 24) {
            sun.light_flags = s16_le(payload, 22);
        }
        if (payload.size() >= 28) {
            sun.raw_diffuse = s32_le(payload, 24);
            sun.diffuse_intensity = static_cast<float>(sun.raw_diffuse) * (1.0f / 65536.0f);
        }
    } else {
        // Compact synthetic buffer starting direction at offset 0
        sun.dir_x = static_cast<float>(s32_le(payload, 0)) * (1.0f / 65536.0f);
        sun.dir_y = static_cast<float>(s32_le(payload, 4)) * (1.0f / 65536.0f);
        sun.dir_z = static_cast<float>(s32_le(payload, 8)) * (1.0f / 65536.0f);
        if (payload.size() >= 16) {
            sun.ambient_intensity = static_cast<float>(s32_le(payload, 12)) * (1.0f / 65536.0f);
        }
        if (payload.size() >= 20) {
            sun.diffuse_intensity = static_cast<float>(s32_le(payload, 16)) * (1.0f / 65536.0f);
        }
    }
    return sun;
}

float native_vertex_light(const SunLight& light, math::Vec3 normal,
                          math::Vec3 position, float object_modifier) {
    math::Vec3 direction{light.dir_x, light.dir_y, light.dir_z};
    if (light.light_flags == 0) {
        direction.x -= position.x;
        direction.y -= position.y;
        direction.z -= position.z;
    }
    if (!std::isfinite(direction.x) || !std::isfinite(direction.y) ||
        !std::isfinite(direction.z) || !std::isfinite(normal.x) ||
        !std::isfinite(normal.y) || !std::isfinite(normal.z) ||
        !std::isfinite(object_modifier))
        throw std::invalid_argument("invalid native vertex light state");
    const float norm = native_approximate_length(direction);
    float cosine = 1.0f;
    const bool use_direction = light.light_flags != 0 ? norm >= 1.0e-7f :
        std::abs(direction.x) >= 1.0e-7f || std::abs(direction.y) >= 1.0e-7f ||
        std::abs(direction.z) >= 1.0e-7f;
    if (use_direction) {
        cosine = static_cast<float>((static_cast<double>(normal.x) * direction.x +
            static_cast<double>(normal.y) * direction.y +
            static_cast<double>(normal.z) * direction.z) / norm);
    }
    return std::min(1.0f, std::max(cosine * 5.0f,
        static_cast<float>(light.raw_ambient) / 256.0f) * object_modifier);
}

float native_damage_shade(std::uint16_t node_code, unsigned damage_level, bool brightens) noexcept {
    if ((node_code & 0x100u) == 0 && (node_code & 0xf0u) != 0x50u) return 1.0f;
    const float level = static_cast<float>(damage_level & 0xfu) / 15.0f;
    return brightens ? level + 1.0f : 1.0f - level;
}

HorizonBackdrop decode_hrzm(std::span<const std::uint8_t> data) {
    std::span<const std::uint8_t> payload = data;
    if (has_chunk_tag(payload, "HRZM")) {
        payload = payload.subspan(8);
    }
    if (payload.size() < 4) throw std::runtime_error("HRZM chunk too short");

    HorizonBackdrop hrzm;
    hrzm.horizon_mesh_id = s16_le(payload, 0);
    if (payload.size() >= 8) {
        hrzm.height_offset = static_cast<float>(s32_le(payload, 4));
    }
    if (payload.size() >= 12 && s32_le(payload, 8) != 0) {
        hrzm.rotation_scale = static_cast<float>(s32_le(payload, 8)) * (1.0f / 65536.0f);
    } else {
        hrzm.rotation_scale = 1.0f;
    }
    return hrzm;
}

ViewportView decode_view(std::span<const std::uint8_t> data) {
    std::span<const std::uint8_t> payload = data;
    if (has_chunk_tag(payload, "VIEW")) {
        payload = payload.subspan(8);
    }
    if (payload.size() < 8) throw std::runtime_error("VIEW chunk too short");

    ViewportView view;
    view.near_distance = static_cast<float>(s32_le(payload, 0)); // fild +8 -> 0x10182474
    view.far_distance = static_cast<float>(s32_le(payload, 4));  // fild +0xc -> 0x10182478
    return view;
}

LightingTable decode_ltbl(std::span<const std::uint8_t> data) {
    std::span<const std::uint8_t> payload = data;
    if (has_chunk_tag(payload, "LTBL")) {
        payload = payload.subspan(8);
    }
    if (payload.size() < 2) throw std::runtime_error("LTBL chunk too short");

    LightingTable tbl;
    tbl.table_id = s16_le(payload, 0);
    std::string name;
    for (std::size_t i = 2; i < payload.size() && i < 16; ++i) {
        if (payload[i] == 0) break;
        name += static_cast<char>(payload[i]);
    }
    tbl.table_name = std::move(name);
    return tbl;
}

EnvironmentSimulation compute_first_environment(const PlanetEnvironment& planet) {
    EnvironmentSimulation sim;
    const std::int32_t period = planet.day_period_seconds != 0 ? planet.day_period_seconds :
        static_cast<std::int32_t>(planet.atmospheric_density);
    const std::int32_t hour = period / 24;
    sim.day_phase_boundaries = {hour * 5, hour * 7, hour * 17, hour * 19};
    sim.fog_distances = sim.day_phase_boundaries; // Compatibility for older callers.
    sim.simulation_gravity = planet.gravity * 0.0296f;
    sim.earth_gravity = sim.simulation_gravity * 33.783783f;
    return sim;
}

NativeDayPhase native_day_phase(std::int32_t day_period_seconds, std::int32_t time_of_day_seconds) {
    if (day_period_seconds <= 0 || time_of_day_seconds < 0)
        throw std::invalid_argument("invalid native day clock");
    const auto hour = day_period_seconds / 24;
    const auto clock = time_of_day_seconds % day_period_seconds;
    std::uint8_t phase = 3;
    constexpr std::array<int, 4> hours{5, 7, 17, 19};
    for (std::uint8_t index = 0; index < hours.size(); ++index)
        if (hour * hours[index] <= clock) phase = index;
    constexpr std::array<std::uint8_t, 4> palettes{4, 0, 4, 8};
    constexpr std::array<std::uint32_t, 4> transitions{2715, 2715, 3620, 2715};
    return {phase, palettes[phase], transitions[phase]};
}

void NativePaletteFade::start(std::span<const std::uint8_t> from, std::span<const std::uint8_t> to,
                              std::int32_t ticks, std::int32_t elapsed_ticks) noexcept {
    std::int32_t frames = 20;
    if (elapsed_ticks < 0) frames = 10;
    else if (elapsed_ticks > 0)
        frames = static_cast<std::int32_t>(static_cast<double>(ticks) / elapsed_ticks + 0.5);
    if (frames == 0) frames = 1;
    for (std::size_t i = 0; i < current.size(); ++i) {
        const auto a = i < from.size() ? from[i] : std::uint8_t{};
        const auto b = i < to.size() ? to[i] : std::uint8_t{};
        current[i] = a;
        delta[i] = static_cast<std::int8_t>(static_cast<std::uint8_t>(b - a));
        accum[i] = 0;
    }
    steps = frames;
    step = 0;
}

void NativePaletteFade::advance() noexcept {
    if (step >= steps) return;
    for (std::size_t i = 0; i < current.size(); ++i) {
        const auto sum = static_cast<std::int16_t>(delta[i] + accum[i]);
        current[i] = static_cast<std::uint8_t>(current[i] + static_cast<std::int8_t>(sum / steps));
        accum[i] = static_cast<std::int16_t>(sum % steps);
    }
    ++step;
}

NativeDayClock NativeDayClock::start(std::int32_t period_seconds, std::int32_t year,
                                     std::int32_t start_phase, std::int32_t start_day) {
    NativeDayClock c;
    c.period = std::max(1, period_seconds);
    c.days_per_year = std::max(1, year);
    c.day = start_day;
    const auto hour = c.period / 24;
    constexpr std::array<std::int32_t, 4> hours{5, 7, 17, 19};
    if (start_phase >= 0 && start_phase < 4) c.time_of_day = hour * hours[static_cast<std::size_t>(start_phase)];
    c.epoch = c.time_of_day;
    c.applied = -1;
    return c;
}

NativeLightColor native_light_color(std::uint8_t slot) noexcept {
    switch (slot) {
    case 0x0c: return {true, 0, 255, 8};   // night vision
    case 0x10: return {true, 0, 0, 0};
    case 0x11: return {true, 255, 8, 8};
    default: return {};
    }
}

void native_sky_fill_flags(NativeSkyFillFlags& f, bool textured_sky, bool textured_ground) noexcept {
    f.fill_ground = !textured_ground;
    if (textured_sky) f.fill_sky = false;
    else { f.hrzm_band = false; f.fill_sky = true; }
}

std::optional<NativeDayClock::Fade> NativeDayClock::set_night_vision(bool on, bool damaged) noexcept {
    if (night_vision == on) return std::nullopt;
    if (on) {
        if (damaged) return std::nullopt;
        night_vision = true;
        fades_enabled = false;
        return Fade{12, 0xb5};
    }
    fades_enabled = true;
    applied = -1;
    next_eval = 0;
    return Fade{0, 0xb5};
}

std::optional<NativeDayClock::Fade> NativeDayClock::update(std::int64_t now, bool damaged) noexcept {
    std::optional<Fade> out;
    if (damaged && night_vision) { // FUN_10008260 prologue
        out = set_night_vision(false, damaged);
        night_vision = false;
    }
    if (frames < 2) {
        ++frames;
        next_eval = 0;
        return out;
    }
    if (now < next_eval) return out;
    next_eval = now + 0x712;
    const auto clock = static_cast<std::int32_t>((now / 181 + epoch) % period);
    if (clock < time_of_day) day = (day + 1) % days_per_year;
    const auto phase = native_day_phase(period, clock);
    time_of_day = clock;
    if (!fades_enabled || applied != -1) return out;
    auto ticks = static_cast<std::int32_t>(phase.transition_ticks);
    if (night_vision) { // FUN_10008330: first day fade after night vision off
        night_vision = false;
        ticks = 0xb5;
    }
    if (frames == 2) {
        ticks = 0x16a;
        frames = 3;
    }
    applied = phase.phase;
    return Fade{phase.palette_slot, ticks};
}

GroundTargetRecord decode_gt(std::span<const std::uint8_t> data) {
    std::span<const std::uint8_t> payload = data;
    if (payload.size() >= 8 &&
        payload[0] == 'G' && payload[1] == 'T' &&
        (payload[2] == 0 || payload[2] == ' ') && (payload[3] == 0 || payload[3] == ' ')) {
        payload = payload.subspan(8);
    }
    if (payload.size() < 18) throw std::runtime_error("GT chunk too short");

    GroundTargetRecord gt;
    gt.intact_object_id = s16_le(payload, 0);
    gt.destroyed_object_id = s16_le(payload, 2);
    gt.hit_points = s16_le(payload, 16);
    return gt;
}

PtblPath decode_ptbl(std::span<const std::uint8_t> data) {
    std::span<const std::uint8_t> payload = data;
    if (has_chunk_tag(payload, "PTBL")) {
        payload = payload.subspan(8);
    }
    if (payload.size() < 64) throw std::runtime_error("PTBL chunk too short");

    PtblPath path;
    for (std::size_t i = 0; i < 64; ++i) {
        if (payload[i] == 0) break;
        path.name += static_cast<char>(payload[i]);
    }

    const std::size_t point_count = (payload.size() - 64u) / 28u;
    path.points.reserve(point_count);
    for (std::size_t i = 0; i < point_count; ++i) {
        const std::size_t base = 64u + i * 28u;
        PtblControlPoint pt;
        pt.x = static_cast<float>(s32_le(payload, base + 0));
        pt.y = static_cast<float>(s32_le(payload, base + 4));
        pt.z = static_cast<float>(s32_le(payload, base + 8));
        pt.rx = static_cast<float>(s32_le(payload, base + 12));
        pt.ry = static_cast<float>(s32_le(payload, base + 16));
        pt.rz = static_cast<float>(s32_le(payload, base + 20));
        pt.param = static_cast<float>(s32_le(payload, base + 24));
        path.points.push_back(pt);
    }
    return path;
}

FtblFormation decode_ftbl(std::span<const std::uint8_t> data) {
    std::span<const std::uint8_t> payload = data;
    if (has_chunk_tag(payload, "FTBL")) {
        payload = payload.subspan(8);
    }
    if (payload.size() < 16) throw std::runtime_error("FTBL chunk too short");

    FtblFormation form;
    for (std::size_t i = 0; i < 16; ++i) {
        if (payload[i] == 0) break;
        form.name += static_cast<char>(payload[i]);
    }

    const std::size_t slot_count = (payload.size() - 16u) / 12u;
    form.slots.reserve(slot_count);
    for (std::size_t i = 0; i < slot_count; ++i) {
        const std::size_t base = 16u + i * 12u;
        FtblSlot slot;
        slot.offset_x = static_cast<float>(s32_le(payload, base + 0));
        slot.offset_z = static_cast<float>(s32_le(payload, base + 4));
        slot.angle_deg = static_cast<float>(s32_le(payload, base + 8)) * (1.0f / 65536.0f);
        form.slots.push_back(slot);
    }
    return form;
}

} // namespace mech2
