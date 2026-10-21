#pragma once

#include "mech2/assets.hpp"
#include "mech2/hud2d.hpp"
#include "mech2/textures.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace mech2 {

// ============================================================================
// 1. ATI3DCIF C3D_VTCF 40-Byte Vertex Structure (0x100e5180 / 0x100e4ef0)
// ============================================================================

struct C3dVertex {
    float x{0.0f}; // +0x00: Screen X coordinate
    float y{0.0f}; // +0x04: Screen Y coordinate
    float z{1.0f}; // +0x08: Depth / Z
    float s{0.0f}; // +0x0c: Homogeneous texture U (u / width * w)
    float t{0.0f}; // +0x10: Homogeneous texture V (v / height * w)
    float w{1.0f}; // +0x14: Homogeneous reciprocal depth (scale / z_eye, or 1.0f affine)
    float r{0.0f}; // +0x18: Red channel [0.0f .. 255.0f]
    float g{0.0f}; // +0x1c: Green channel [0.0f .. 255.0f]
    float b{0.0f}; // +0x20: Blue channel [0.0f .. 255.0f]
    float a{255.0f}; // +0x24: Alpha channel [0.0f .. 255.0f]
};
static_assert(sizeof(C3dVertex) == 40, "C3dVertex must match 40-byte (0x28) C3D_VTCF layout");

// Clipping planes mask passed to FUN_100266f0 (0x100266f0)
namespace ClipMask {
constexpr std::uint32_t Left = 0x1;
constexpr std::uint32_t Right = 0x2;
constexpr std::uint32_t Top = 0x4;
constexpr std::uint32_t Bottom = 0x8;
constexpr std::uint32_t All = 0xf;
} // namespace ClipMask

// Attribute interpolation flags passed to FUN_10064eb0 (0x10064eb0)
namespace InterpFlags {
constexpr std::uint32_t None = 0x0;
constexpr std::uint32_t Rgb = 0x1;
constexpr std::uint32_t Alpha = 0x2;
constexpr std::uint32_t Uv = 0x4;
constexpr std::uint32_t W = 0x8;
constexpr std::uint32_t TexturedDefault = Rgb | Uv | W; // 0x0d in FUN_1002bd20
} // namespace InterpFlags

// ============================================================================
// 2. Reverse-Engineered Rasterizer & ATI3DCIF Helpers
// ============================================================================

// Edge intersection interpolator (FUN_10064eb0 at 0x10064eb0).
// axis: 1 = clip X against clip_val, 2 = clip Y against clip_val.
C3dVertex interpolate_clip_edge(
    int axis,
    const C3dVertex& v_start,
    float clip_val,
    const C3dVertex& v_end,
    std::uint32_t interp_flags) noexcept;

// 2D Sutherland-Hodgman screen-space polygon clipper (FUN_100266f0 at 0x100266f0).
// Clips polygon against [0, max_x] x [0, max_y] according to clip_mask.
std::vector<C3dVertex> clip_polygon_2d(
    std::span<const C3dVertex> vertices,
    float max_x,
    float max_y,
    std::uint32_t clip_mask = ClipMask::All,
    std::uint32_t interp_flags = InterpFlags::TexturedDefault);

// Canopy glass UV rotation around (0.5, 0.5) (FUN_1002bcd0 at 0x1002bcd0).
void rotate_uv_center(float& u, float& v, float cos_theta, float sin_theta) noexcept;

// Hardware mipmap 2x2 box-filter downsampler on 16-bit ARGB1555/RGB555 texels
// (FUN_100643b0 at 0x100643b0). Downsamples (2^(level+1))^2 -> (2^level)^2.
std::vector<std::uint16_t> downsample_rgb555_mipmap(
    std::span<const std::uint16_t> src,
    std::uint8_t target_log2_size);

// Converts 6-bit VGA .COL palette bytes into float RGB [0..252] table (FUN_10063d50 at 0x10063d50).
struct PaletteFloatTable {
    std::array<float, 256 * 3> rgb{}; // [index * 3 + 0]=R, [+1]=G, [+2]=B

    RgbColor lookup(std::uint8_t index, float shade = 1.0f) const noexcept;
};
PaletteFloatTable build_palette_float_table(const Palette& pal) noexcept;

// ============================================================================
// 3. Scene Material & Texture Context (CEL .555 + PAL + LUMA + TextureTable)
// ============================================================================

struct SceneMaterialContext {
    bool image_enhancement{}; // DAT_1018251c == 1: black fill followed by colored edges.
    bool xray{}; // DAT_1018251c == 2 (the xray code): 0x1002a096 adds 0x2000 to each face's class.
    bool texture_filter{true}; // FUN_100628c0 global ATI filter permission.
    bool texture_perspective{true}; // Inverse DAT_10182534, FUN_10062a00.
    std::uint16_t texture_disable_mask{}; // DAT_10182538, object 0x300 / terrain 0x800.
    TextureTable texture_table;
    std::unordered_map<std::uint16_t, Image> cel_images;
    std::unordered_map<std::uint16_t, RgbColor> cel_average_colors; // For Mode 0xf (FUN_1002c5e0)
    Palette palette{};
    PaletteFloatTable palette_floats{};
    std::optional<LumaTable> luma_table;
    float canopy_uv_angle_deg{15.0f};
    float canopy_uv_pan{0.0f};
    // DAT_101827a8 / DAT_10094ce0..e8 (FUN_1002a970): when set, FUN_1002bd20,
    // FUN_1002c630 and FUN_1002c740 give every textured vertex this color instead
    // of white or the vertex light (night vision is (0,255,8)).
    bool light_color_enabled{false};
    RgbColor light_color{255, 255, 255};

    // Resolves a polygon texture binding (e.g. 256 + (attr & 0xff)) to a decoded CEL Image.
    const Image* resolve_binding_image(int binding) const noexcept;
    // Resolves Mode 15 (0xf) average color from a texture binding (FUN_1002c5e0).
    RgbColor resolve_mode15_color(int binding) const noexcept;
};
// Normal material hook, LAB_1002a358/0x1002a378 (entry 0x1002a0c0).
std::uint16_t native_texture_face_attr(std::uint16_t code, std::uint16_t attr,
                                     std::uint16_t disable_mask) noexcept;

// Loads the TextureTable, referenced .555 CEL textures, .COL palette, and STANDARD.TBL LUMA
// for a BWD scene (or fallback TIMBRWLF.BWD texture bindings for standalone WTB inspection).
SceneMaterialContext load_scene_materials(
    const Project& project,
    const Entry* bwd_entry = nullptr);

// ============================================================================
// 4. Deterministic Z-Buffered Software Polygon & Triangle Rasterizer
// ============================================================================

struct RasterVertex3D {
    float cam_x{0.0f};
    float cam_y{0.0f};
    float cam_z{0.0f}; // Camera-space depth (> 0 in front of camera)
    float u{0.0f};     // Raw WTB vertex U texel coordinate
    float v{0.0f};     // Raw WTB vertex V texel coordinate
    float shade{1.0f}; // Per-vertex lighting intensity [0.0f .. 1.0f] (+0x38 in MW2.DLL)
    RgbColor vertex_color{255, 255, 255}; // Used when Mode 4 has explicit vertex colors
};

class SoftwareFramebuffer {
public:
    SoftwareFramebuffer(int width, int height);

    int width() const noexcept { return width_; }
    int height() const noexcept { return height_; }
    std::vector<std::uint8_t>& rgb() noexcept { return rgb_; }
    const std::vector<std::uint8_t>& rgb() const noexcept { return rgb_; }
    const std::vector<float>& zbuffer() const noexcept { return zbuffer_; }

    void clear(std::uint8_t r = 14, std::uint8_t g = 19, std::uint8_t b = 28) noexcept;
    void clear_depth() noexcept;
    // ATI3DCIF sets no Z state (no C3D_ERS_Z_* in any ContextSetState call): with the test
    // off, triangles draw in submission order (painter's order) and still record depth.
    void set_depth_test(bool enabled) noexcept { depth_test_ = enabled; }
    bool depth_test_enabled() const noexcept { return depth_test_; }

    void set_pixel(int x, int y, std::uint8_t r, std::uint8_t g, std::uint8_t b) noexcept;
    RgbColor get_pixel(int x, int y) const noexcept;

    void draw_line(float x0, float y0, float x1, float y1,
                   std::uint8_t r, std::uint8_t g, std::uint8_t b) noexcept;

    // Rasterizes a single clipped screen-space triangle (C3D_VTCF vertices) with Z-buffering,
    // perspective-correct 1/w UV interpolation, color-key transparency, or alpha blending.
    // Mode 3 faces: FUN_1002a530's camera-facing sprite square.
    void rasterize_sprite(std::uint16_t face_attr, std::span<const RasterVertex3D> verts, float focal_length,
                          const SceneMaterialContext& materials, float near_z);
    void rasterize_triangle(
        const C3dVertex& v0,
        const C3dVertex& v1,
        const C3dVertex& v2,
        const Image* texture = nullptr,
        bool perspective_uv = true,
        bool bilinear_filter = false,
        bool texel_alpha = false,
        bool alpha_blend = false,
        bool decal_bias = false) noexcept;

    // Full polygon material dispatcher & clipper matching FUN_10026b30 -> FUN_1002bd20 / FUN_10026f90.
    // Performs near-plane clipping in camera space, projects to screen space, normalizes UVs,
    // clips in 2D via clip_polygon_2d, fan-triangulates (FUN_10063eb0), and rasterizes.
    void rasterize_polygon(
        std::uint16_t face_attr,
        std::span<const RasterVertex3D> poly_verts,
        float focal_length,
        const SceneMaterialContext& materials,
        bool enable_lighting = true,
        float near_z = 0.05f,
        bool force_affine_textures = false);
    // The same dispatch for vertices already projected (the orthographic LAB_100013a0 path):
    // `screen` holds each vertex's pixel position, and cam_z its depth (+8), from which
    // FUN_1002bd20 still takes w = camera +0x8c / depth.
    void rasterize_screen_polygon(
        std::uint16_t face_attr,
        std::span<const RasterVertex3D> vertices,
        std::span<const std::array<float, 2>> screen,
        const SceneMaterialContext& materials,
        bool enable_lighting = true,
        bool native_affine_keyed_modes = true,
        bool force_affine_textures = false);

private:
    int width_{0};
    int height_{0};
    std::vector<std::uint8_t> rgb_;
    std::vector<float> zbuffer_;
    bool depth_test_{true};
};

} // namespace mech2
