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
// The main view's material hook LAB_1002a0c0 (DAT_10182548, FUN_10004620), normal path:
// the word a queued world polygon is drawn with. Mode 0 takes palette index (light << 4) |
// (colour >> 4), modes 1 and 4 (light << 4), mode 2 (attr & 0xff0) >> 4; textured modes
// lose the light nibble and, with their texture category masked, become mode 15.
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

// A renderer that takes the framebuffer's triangles (a GPU). It receives, in submission order:
// triangles with their ATI3DCIF state, the CPU's 2D pixel writes as layers (drawn over what is
// there, without depth), and depth clears; read_back executes everything so far and returns the
// frame's colour (RGB) and depth (camera depth, infinity where cleared).
struct FramebufferTriangleState {
    const Image* texture{};
    bool perspective_uv{true}, bilinear_filter{}, texel_alpha{}, alpha_blend{}, decal_bias{};
    bool depth_test{true};
};
class FramebufferBackend {
public:
    virtual ~FramebufferBackend() = default;
    virtual void triangle(const C3dVertex& v0, const C3dVertex& v1, const C3dVertex& v2,
                          const FramebufferTriangleState& state) = 0;
    // `rgb` is width * height * 3; pixels whose coverage byte is zero are left untouched.
    // `bounds` is the covered rectangle {x0, y0, x1, y1} (inclusive).
    virtual void layer(std::span<const std::uint8_t> rgb, std::span<const std::uint8_t> coverage,
                       const std::array<int, 4>& bounds) = 0;
    virtual void clear_depth() = 0;
    // One color over the inclusive rectangle {x0, y0, x1, y1}, in order with the triangles and
    // layers (the frame's clear and large flat fills, which then need no CPU layer).
    virtual void fill(const std::array<int, 4>& rect, std::uint8_t r, std::uint8_t g, std::uint8_t b) = 0;
    virtual void read_back(std::span<std::uint8_t> rgb, std::span<float> depth) = 0;
};

class SoftwareFramebuffer {
public:
    SoftwareFramebuffer(int width, int height);

    int width() const noexcept { return width_; }
    int height() const noexcept { return height_; }
    // Reading the pixels or depth of a deferred frame first reads the backend's work back.
    std::vector<std::uint8_t>& rgb() noexcept { materialize(); return rgb_; }
    const std::vector<std::uint8_t>& rgb() const noexcept { const_cast<SoftwareFramebuffer*>(this)->materialize(); return rgb_; }
    const std::vector<float>& zbuffer() const noexcept { const_cast<SoftwareFramebuffer*>(this)->materialize(); return zbuffer_; }

    // Deferred frames: triangles go to `backend` in submission order, and pixel writes collect
    // in a CPU layer that the backend composites before the next triangle (so 2D drawn between
    // 3D passes keeps its place). Any pixel or depth read executes the backend's work and reads
    // it back; the rest of that frame then rasterises here, and end_deferred hands the whole
    // frame to the backend as one layer. The first operation of a deferred frame is expected to
    // be clear(), as the backend starts each frame cleared.
    void begin_deferred(FramebufferBackend* backend);
    void end_deferred();
    bool deferred() const noexcept { return backend_ != nullptr; }

    void clear(std::uint8_t r = 14, std::uint8_t g = 19, std::uint8_t b = 28) noexcept;
    void clear_depth() noexcept;
    // ATI3DCIF sets no Z state (no C3D_ERS_Z_* in any ContextSetState call): with the test
    // off, triangles draw in submission order (painter's order) and still record depth.
    void set_depth_test(bool enabled) noexcept { depth_test_ = enabled; }
    bool depth_test_enabled() const noexcept { return depth_test_; }

    void set_pixel(int x, int y, std::uint8_t r, std::uint8_t g, std::uint8_t b) noexcept;
    // set_pixel over [x0, x1) x [y0, y1), clipped to the frame, a row at a time.
    void fill_rect(int x0, int y0, int x1, int y1, std::uint8_t r, std::uint8_t g, std::uint8_t b) noexcept;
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
    void cover(std::size_t pixel, int x, int y) noexcept;
    void flush_layer();
    void materialize();
    int width_{0};
    int height_{0};
    std::vector<std::uint8_t> rgb_;
    std::vector<float> zbuffer_;
    bool depth_test_{true};
    FramebufferBackend* backend_{};       // Recording a deferred frame.
    FramebufferBackend* frame_backend_{}; // The deferred frame's backend, kept after a read-back.
    std::vector<std::uint8_t> coverage_;  // The pending layer's written pixels.
    std::array<int, 4> layer_bounds_{};
    bool layer_dirty_{};
    bool read_back_{};
};

// The reference backend: it replays a deferred frame into its own software framebuffer, so a
// deferred frame must come out bit-identical to the same frame drawn directly (the GPU renderer's
// ordering, layers and read-backs are checked against it).
class SoftwareReplayBackend final : public FramebufferBackend {
public:
    // Starts a frame as a GPU would: black and cleared depth.
    void begin_frame(int width, int height);
    void triangle(const C3dVertex& v0, const C3dVertex& v1, const C3dVertex& v2,
                  const FramebufferTriangleState& state) override;
    void layer(std::span<const std::uint8_t> rgb, std::span<const std::uint8_t> coverage,
               const std::array<int, 4>& bounds) override;
    void clear_depth() override;
    void fill(const std::array<int, 4>& rect, std::uint8_t r, std::uint8_t g, std::uint8_t b) override;
    void read_back(std::span<std::uint8_t> rgb, std::span<float> depth) override;
    const SoftwareFramebuffer& frame() const noexcept { return *target_; }

private:
    std::optional<SoftwareFramebuffer> target_;
};

// FUN_1003e680 (DUMP_GIF, CTRL+P): the file "mw2%04d.888" holds two 16-bit words and then
// every pixel of the frame as red, green and blue bytes, each the 5:5:5 channel shifted left
// by 3. The original writes the two words from locals it never sets; the port writes the
// frame's width and height there. `rgb` is width * height * 3 bytes.
[[nodiscard]] std::vector<std::uint8_t> native_image_dump(int width, int height, std::span<const std::uint8_t> rgb);
// The name of dump `index` (DAT_1018e090, 0 to 999; no file is written past that).
[[nodiscard]] std::string native_image_dump_name(int index);

} // namespace mech2
