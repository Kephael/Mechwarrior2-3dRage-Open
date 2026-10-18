#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace mech2 {

// Weather bitmask flags defined in ClimateEnvironment (CLIM)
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
    float horizon_distance{0.0f};        // Visibility / horizon distance in world units (DAT_101808c0)
    float atmospheric_density{0.0f};     // Atmospheric density / barometric scale (DAT_1017edec)
    std::int32_t sky_color_index{0};     // Sky color palette index (offset 4)
    std::int32_t ground_color_index{0};  // Ground color palette index (offset 16)
    float min_clip_distance{0.0f};       // Near clipping plane distance (DAT_1017d758)
    float max_clip_distance{0.0f};       // Far clipping plane distance (DAT_1017d75c)
    std::int32_t days_per_year{365};     // Planetary orbital year length in days (DAT_1017edf0)
    std::int32_t day_length_ticks{27000};// Day rotation period in ticks/ms (offset 20)
    std::int16_t ambient_temperature{20};// Temperature in degrees Celsius (DAT_1017ee00, offset 28)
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
    float ambient_intensity{0.2f};        // Normalized ambient illumination (0.0 .. 1.0)
    float diffuse_intensity{0.8f};        // Diffuse lighting intensity scale
    std::int16_t raw_ambient{20};         // Raw ambient illumination parameter (DAT_101824dc + 0x2a)
    std::int32_t raw_diffuse{40000};      // Raw diffuse lighting scale (DAT_1018252c)
};

// HRZM chunk (32 bytes total: 8-byte chunk header + 24-byte payload)
struct HorizonBackdrop {
    std::int16_t horizon_mesh_id{0};      // Backdrop mesh geometry ID (DAT_1018272c)
    float rotation_scale{1.0f};           // Backdrop rotation multiplier
    float height_offset{0.0f};            // Vertical height displacement (DAT_10182550)
};

// VIEW chunk (16 bytes total: 8-byte chunk header + 8-byte payload)
struct ViewportView {
    std::int16_t camera_object_id{0};     // Camera node object ID (64 or 0 in corpus)
    std::int16_t viewport_index{0};       // Viewport slot index (0 = primary forward)
    float view_distance{0.0f};            // Initial camera view distance / clip range
};

// LTBL chunk (24 bytes total: 8-byte chunk header + 16-byte payload)
struct LightingTable {
    std::int16_t table_id{0};             // Lighting table ID in TABL category (2 or 3 in corpus)
    std::string table_name;               // Symbolic table name ("standard", "training")
};

// Runtime environment simulation state derived by FUN_100081d0 (FirstEnvironment)
struct EnvironmentSimulation {
    std::array<std::int32_t, 4> fog_distances{}; // Fog thresholds: (density / 24) * [5, 7, 17, 19]
    float simulation_gravity{0.0f};              // Internal simulation gravity scale
    float earth_gravity{0.0f};                   // Restored standard Earth gravity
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

} // namespace mech2
