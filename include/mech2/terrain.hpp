#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include "mech2/math.hpp"

namespace mech2 {

// Prototype weather flags. The native CLIM dispatcher does not establish these
// meanings; all shipped CLIM payloads are zero.
enum WeatherFlagBits : std::int16_t {
    WeatherFlag_None = 0,
    WeatherFlag_Dust = 1 << 0,
    WeatherFlag_Snow = 1 << 1,
    WeatherFlag_Rain = 1 << 2,
};

// PLNT chunk (80 bytes total: 8-byte chunk header + 72-byte payload)
// Decoded by FUN_1003bb70, configured by FUN_100081d0 (FirstEnvironment)
struct PlanetEnvironment {
    float gravity{1.0f};                 // In Earth Gs (1.0 = standard gravity, 65536 in 16.16 fixed-point)
    float horizon_distance{0.0f};        // DAT_101808c0; also native rising-jet damping denominator
    float atmospheric_density{0.0f};     // Legacy alias for day_period_seconds; NOT density/fog.
    std::int32_t sky_color_index{0};     // Legacy name for unused PLNT +4; NOT a proven sky color.
    std::int32_t ground_color_index{0};  // Legacy name for unused PLNT +16; NOT a proven ground color.
    float min_clip_distance{0.0f};       // Legacy name: auxiliary map ramp start, not perspective clipping.
    float max_clip_distance{0.0f};       // Legacy name: auxiliary map ramp end, not perspective clipping.
    std::int32_t days_per_year{365};     // Planetary orbital year length in days (DAT_1017edf0)
    std::int32_t day_length_ticks{27000};// Legacy name for unread PLNT +20; not the native day period.
    std::int16_t ambient_temperature{20};// Temperature in degrees Celsius (DAT_1017ee00, offset 28)
    std::int32_t day_period_seconds{0};  // PLNT +12 / DAT_1017edec, used by native day/night clock.
    bool hrzm_band{};                    // PLNT +0x44 == 0 (DAT_10182504, FUN_1003bb70).
    // PLNT +0x34 != 0 (DAT_10182738, 0x1003bc38): FUN_1002b370 shades a damaged mover part by
    // 1 + level / 15 instead of 1 - level / 15 (native_damage_shade). Set in 16 of 55 worlds.
    bool damage_brightens{};
    // PLNT +0x38 == 0 (DAT_1018e9a0, 0x1003bc51): FUN_10043430's effect light and palette
    // flash. Every shipped world stores 1 there, so no shipped mission has them.
    bool effect_lights{};
    // PLNT +44 as 16.16 when positive (FUN_1003bb70 -> DAT_101808c4, initially 0.125): the
    // heading-projected ground normal a standing or walking mover must exceed before the
    // slope term of FUN_100196a0 changes its scalar speed (1.0 on YELL, 0.3 PROV, 0.6 AMY).
    float slope_threshold{0.125f};
};

// CLIM chunk (32 bytes total: 8-byte chunk header + 24-byte payload)
struct ClimateEnvironment {
    std::int16_t ambient_temperature{20}; // Degrees Celsius (DAT_1017ede8)
    std::int16_t weather_flags{0};        // Dust, snow, rain bitmask flags
    std::int32_t climate_type{0};         // Climate classification identifier

    constexpr bool has_dust() const noexcept { return (weather_flags & WeatherFlag_Dust) != 0; }
    constexpr bool has_snow() const noexcept { return (weather_flags & WeatherFlag_Snow) != 0; }
    constexpr bool has_rain() const noexcept { return (weather_flags & WeatherFlag_Rain) != 0; }
};

// LITE chunk (40 bytes total: 8-byte chunk header + 32-byte payload)
struct SunLight {
    float dir_x{0.0f};                    // Sun directional vector X (DAT_10182454)
    float dir_y{1.0f};                    // Sun directional vector Y (DAT_10182458)
    float dir_z{0.0f};                    // Sun directional vector Z (DAT_1018245c)
    float ambient_intensity{20.0f / 256.0f}; // Native raw_ambient / 256 floor.
    float diffuse_intensity{0.8f};        // Legacy interpretation of +24; NOT a native diffuse multiplier.
    std::int16_t raw_ambient{20};         // Raw ambient illumination parameter (DAT_101824dc + 0x2a)
    std::int32_t raw_diffuse{40000};      // Legacy name for DAT_1018252c; positive enables a lighting path.
    std::int16_t light_flags{1};          // +22: zero positional light, nonzero directional light.
};

// FUN_1002b370: native normal dot light / approximate length, gain 5,
// raw ambient floor /256, object shading multiplier, then upper clamp 1.
float native_vertex_light(const SunLight& light, math::Vec3 world_normal,
                          math::Vec3 world_position, float object_modifier = 1.0f);
// FUN_1002b370 (0x1002b8ee..0x1002b97c), the object shading multiplier: a mover part (node
// code & 0x100) or debris (class 0x50) takes its damage level, the node word's bits 0xf0, as
// 1 - level / 15, or 1 + level / 15 on a planet whose PLNT +0x34 is set. Everything else 1.
[[nodiscard]] float native_damage_shade(std::uint16_t node_code, unsigned damage_level, bool brightens) noexcept;

// HRZM chunk (32 bytes total: 8-byte chunk header + 24-byte payload).
// Legacy API names retained; no native mountain mesh binding is established.
struct HorizonBackdrop {
    std::int16_t horizon_mesh_id{0};      // Low half of copied +0 word; purpose unverified.
    float rotation_scale{1.0f};           // Legacy +8 interpretation; not consumed by native loader caller.
    float height_offset{0.0f};            // Horizon screen band size (DAT_10182550).
};

// VIEW chunk (16 bytes total: 8-byte chunk header + 8-byte payload). FUN_1003bb70's VIEW case
// (0x1003bd10) stores its two ints as floats in the camera record 0x10182438.
struct ViewportView {
    // Camera +0x3c (0x10182474), 64 in every world but TAUP's 0. FUN_1002e820 overwrites it with
    // the viewport's focal * 0.5 + 1 before a frame is drawn.
    float near_distance{64.0f};
    // Camera +0x40 (0x10182478), 30000 to 260000 by world: FUN_1002ec00 culls a node whose sphere
    // lies beyond it and FUN_1002b370 rejects a face whose vertices all do.
    float far_distance{150000.0f};
};

// LTBL chunk (24 bytes total: 8-byte chunk header + 16-byte payload)
struct LightingTable {
    std::int16_t table_id{0};             // LUMA resource ID; name resolution uses TABL:13 LUMTABLE.TBL.
    std::string table_name;               // Symbolic table name ("standard", "training")
};

// Runtime environment simulation state derived by FUN_100081d0 (FirstEnvironment)
struct EnvironmentSimulation {
    std::array<std::int32_t, 4> fog_distances{}; // Legacy alias for day_phase_boundaries; NOT distances.
    float simulation_gravity{0.0f};              // Internal simulation gravity scale
    float earth_gravity{0.0f};                   // Restored standard Earth gravity
    std::array<std::int32_t, 4> day_phase_boundaries{}; // (day period / 24) * [5, 7, 17, 19].
};

struct NativeDayPhase {
    std::uint8_t phase{};       // 0 dawn, 1 daytime, 2 dusk, 3 nighttime.
    std::uint8_t palette_slot{}; // PALG slot: 4, 0, 4, 8 respectively.
    std::uint32_t transition_ticks{}; // 181 Hz: 2715, 2715, 3620, 2715.
};

// FUN_10008260/0x10008330: phase selection from a native day clock value in
// seconds. This is palette/daylight cycling, not atmospheric distance fog.
NativeDayPhase native_day_phase(std::int32_t day_period_seconds, std::int32_t time_of_day_seconds);

// FUN_1002a970 / FUN_1005ea70 / FUN_1005eb30: a palette fade over whole frames on the
// raw 6-bit PAL bytes. Each channel accumulates (to - from) and advances by the
// accumulator divided by the step count, keeping the remainder (exact at the end).
struct NativePaletteFade {
    std::array<std::uint8_t, 768> current{};
    std::array<std::int8_t, 768> delta{};
    std::array<std::int16_t, 768> accum{};
    std::int32_t steps{};   // param_6: ftol(ticks / elapsed + 0.5), 1 minimum; 20 when elapsed is 0.
    std::int32_t step{};
    [[nodiscard]] bool active() const noexcept { return step < steps; }
    void start(std::span<const std::uint8_t> from, std::span<const std::uint8_t> to,
               std::int32_t ticks, std::int32_t elapsed_ticks) noexcept;
    void advance() noexcept; // One frame (FUN_1002a910).
};

// FUN_1002a970: starting a fade to PALG slot 12/16/17 sets DAT_101827a8 and the
// polygon light color DAT_10094ce0..e8; any other slot clears DAT_101827a8.
struct NativeLightColor {
    bool enabled{};          // DAT_101827a8
    std::uint8_t r{255}, g{255}, b{255}; // DAT_10094ce0..e8 (0..255 floats natively).
};
[[nodiscard]] NativeLightColor native_light_color(std::uint8_t palg_slot) noexcept;

// FUN_10027930 per-frame fill flags. The "Sky"/"Ground" settings overwrite them
// before the horizon switch: DAT_101824fc = !sky, DAT_10182500 = !ground, and an
// untextured sky clears DAT_10182504 (the PLNT HRZM band flag) for the mission.
struct NativeSkyFillFlags {
    bool fill_ground{};  // DAT_10182500
    bool fill_sky{};     // DAT_101824fc
    bool hrzm_band{};    // DAT_10182504
    bool gouraud{true};  // DAT_101824e4 (FUN_10011f50 default 1)
    // Every band store and the FUN_10064930 call need DAT_10182504 && DAT_101824fc.
    [[nodiscard]] bool band_drawn() const noexcept { return hrzm_band && fill_sky && gouraud; }
};
void native_sky_fill_flags(NativeSkyFillFlags& flags, bool textured_sky, bool textured_ground) noexcept;

// FUN_100081d0 / FUN_10008260 / FUN_10008330. The clock evaluates on the third
// frame and every 0x712 ticks afterwards, but FUN_10008330 only fades while
// DAT_1017edd8 is -1, which is reset at mission start and by night vision off: the
// day phase therefore selects one fade per mission (362 ticks for the first).
struct NativeDayClock {
    std::int32_t period{};           // PLNT +12 (DAT_1017edec), seconds.
    std::int32_t days_per_year{365}; // PLNT +8 (DAT_1017edf0).
    std::int32_t day{};              // DAT_1017edf4 (INIT +12).
    std::int32_t time_of_day{};      // DAT_1017edf8
    std::int32_t epoch{};            // DAT_1017edfc
    std::int32_t applied{-1};        // DAT_1017edd8
    std::int32_t frames{};           // DAT_10070064
    std::int64_t next_eval{};        // DAT_10178060
    bool fades_enabled{true};        // DAT_10070060 (cleared while night vision is on)
    bool night_vision{};             // DAT_10178064
    struct Fade { std::uint8_t slot{}; std::int32_t ticks{}; };
    // INIT +8 start phase (or -1) selects the epoch: phase boundary (period / 24) * [5,7,17,19].
    static NativeDayClock start(std::int32_t period_seconds, std::int32_t days_per_year,
                                std::int32_t start_phase, std::int32_t start_day);
    // Per frame at native tick `now`; returns the PALG slot fade to begin, if any
    // (the last of several begun in one frame). A damaged instrument 0 forces night
    // vision off first.
    std::optional<Fade> update(std::int64_t now, bool instrument0_damaged = false) noexcept;
    // FUN_100083b0: on fades to slot 12 over 181 ticks and gates the day fades,
    // refused while instrument 0 (DAT_101124c0 +6) is damaged. Off fades to slot 0,
    // re-arms the day fade (applied = -1, next_eval = 0) but leaves DAT_10178064
    // set: the next FUN_10008330 fade then lasts 181 ticks and clears it.
    std::optional<Fade> set_night_vision(bool on, bool instrument0_damaged) noexcept;
    // INFRARED (0xa6) in FUN_10036440: FUN_100083b0(DAT_10178064 != 1).
    std::optional<Fade> toggle_night_vision(bool instrument0_damaged) noexcept {
        return set_night_vision(!night_vision, instrument0_damaged);
    }
};

// Decodes an 80-byte PLNT chunk (72-byte payload or full chunk)
PlanetEnvironment decode_plnt(std::span<const std::uint8_t> data);

// Decodes a 32-byte CLIM chunk (24-byte payload or full chunk)
ClimateEnvironment decode_clim(std::span<const std::uint8_t> data);

// Decodes a 40-byte LITE chunk (32-byte payload or full chunk)
SunLight decode_lite(std::span<const std::uint8_t> data);

// Decodes a 32-byte HRZM chunk (24-byte payload or full chunk)
HorizonBackdrop decode_hrzm(std::span<const std::uint8_t> data);

// Decodes a 16-byte VIEW chunk (8-byte payload or full chunk)
ViewportView decode_view(std::span<const std::uint8_t> data);

// Decodes a 24-byte LTBL chunk (16-byte payload or full chunk)
LightingTable decode_ltbl(std::span<const std::uint8_t> data);

// Computes simulation fog thresholds and gravity scales according to FUN_100081d0 (FirstEnvironment)
EnvironmentSimulation compute_first_environment(const PlanetEnvironment& planet);

// GT chunk (68-byte payload; ids at +0/+2 (-1 = none), hit points at +16, name strings at +24)
// Decoded by FUN_100252e0 (0x100252e0): pairs an intact destructible structure object
// with its hidden destroyed rubble object and initial hit points.
struct GroundTargetRecord {
    std::int16_t intact_object_id{-1};    // Object ID given flag 0x400 (destructible target)
    std::int16_t destroyed_object_id{-1}; // Rubble object ID hidden until destroyed
    std::int16_t hit_points{0};           // Initial structure hit points (offset +16 in payload)
};

// PTBL chunk (72 + N*28 bytes total: 8-byte chunk header + 64-byte name + N*28-byte control points)
// Decoded by FUN_100406a0 (0x100406a0): spline path table used by TSK Type 5 path followers.
struct PtblControlPoint {
    float x{0.0f};
    float y{0.0f};
    float z{0.0f};
    float rx{0.0f};
    float ry{0.0f};
    float rz{0.0f};
    float param{0.0f};
};

struct PtblPath {
    std::string name;
    std::vector<PtblControlPoint> points;
};

// FTBL chunk (24 + N*12 bytes total: 8-byte chunk header + 16-byte name + N*12-byte slots)
// Decoded by FUN_10040760 (0x10040760): unit formation offset table (up to 8 slots).
struct FtblSlot {
    float offset_x{0.0f};
    float offset_z{0.0f};
    float angle_deg{0.0f}; // Scaled by 1/65536 (1.5258789e-05f) in FUN_10040760
};

struct FtblFormation {
    std::string name;
    std::vector<FtblSlot> slots;
};

// Decodes a GT (Ground Target) chunk (68-byte payload)
GroundTargetRecord decode_gt(std::span<const std::uint8_t> data);

// Decodes a PTBL (Path Table) chunk (64 + N*28 byte payload or full chunk)
PtblPath decode_ptbl(std::span<const std::uint8_t> data);

// Decodes an FTBL (Formation Table) chunk (16 + N*12 byte payload or full chunk)
FtblFormation decode_ftbl(std::span<const std::uint8_t> data);

} // namespace mech2
