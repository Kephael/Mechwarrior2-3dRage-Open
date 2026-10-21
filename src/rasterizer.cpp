#include "mech2/rasterizer.hpp"
#include "mech2/bwd.hpp"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <limits>
#include <stdexcept>

namespace mech2 {
std::uint16_t native_texture_face_attr(std::uint16_t code,std::uint16_t attr,std::uint16_t mask) noexcept {
    const auto mode=attr>>12;
    if(mode==3) {
        if((mask&code)!=0)return static_cast<std::uint16_t>(0xf000|((attr&0xff0)>>4));
    } else if(mode>=5&&mode<=11) {
        if(((mask&0x100)!=0&&((code&0x100)!=0||(code&0xf0)==0x50))||(mask&code)!=0)
            return static_cast<std::uint16_t>(0xf000|(attr&0xff));
    }
    return attr;
}
namespace {

std::string uppercase_str(std::string value) {
    for (auto& c : value) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return value;
}

RgbColor compute_average_color(const Image& img) noexcept {
    if (img.pixels.empty()) return {128, 128, 128};
    std::uint64_t sum_r = 0, sum_g = 0, sum_b = 0;
    for (const auto& p : img.pixels) {
        // FUN_1002c500 accumulates the original five-bit texel components,
        // then divides by pixel_count >> 3. Averaging expanded RGB888 would
        // incorrectly turn a white texture's native 248 into 255.
        sum_r += p.r >> 3;
        sum_g += p.g >> 3;
        sum_b += p.b >> 3;
    }
    // Shipped textures have at least eight pixels. The minimum divisor is a
    // host guard for tiny synthetic textures, outside that native precondition.
    const auto n = std::max<std::uint64_t>(1, img.pixels.size() >> 3);
    return {
        static_cast<std::uint8_t>(sum_r / n),
        static_cast<std::uint8_t>(sum_g / n),
        static_cast<std::uint8_t>(sum_b / n)
    };
}

RgbColor sample_texture_nearest(const Image& tex, float u_norm, float v_norm) noexcept {
    if (tex.width == 0 || tex.height == 0 || tex.pixels.empty()) {
        return {255, 255, 255};
    }
    // Wrap normalized coordinates into [0, 1)
    float u_frac = u_norm - std::floor(u_norm);
    float v_frac = v_norm - std::floor(v_norm);
    if (u_frac < 0.0f) u_frac += 1.0f;
    if (v_frac < 0.0f) v_frac += 1.0f;

    const int tx = std::clamp(static_cast<int>(u_frac * static_cast<float>(tex.width)),
                              0, static_cast<int>(tex.width) - 1);
    const int ty = std::clamp(static_cast<int>(v_frac * static_cast<float>(tex.height)),
                              0, static_cast<int>(tex.height) - 1);
    return tex.pixels[static_cast<std::size_t>(ty) * tex.width + static_cast<std::size_t>(tx)];
}

RgbColor sample_texture_bilinear(const Image& tex, float u_norm, float v_norm) noexcept {
    if (tex.width == 0 || tex.height == 0 || tex.pixels.empty()) {
        return {255, 255, 255};
    }
    float u_frac = u_norm - std::floor(u_norm);
    float v_frac = v_norm - std::floor(v_norm);
    if (u_frac < 0.0f) u_frac += 1.0f;
    if (v_frac < 0.0f) v_frac += 1.0f;

    const float fx = u_frac * static_cast<float>(tex.width) - 0.5f;
    const float fy = v_frac * static_cast<float>(tex.height) - 0.5f;
    const int x0 = static_cast<int>(std::floor(fx));
    const int y0 = static_cast<int>(std::floor(fy));
    const float tx = fx - static_cast<float>(x0);
    const float ty = fy - static_cast<float>(y0);

    const int w = static_cast<int>(tex.width);
    const int h = static_cast<int>(tex.height);
    auto wrap_coord = [](int c, int dim) noexcept {
        int m = c % dim;
        return m < 0 ? m + dim : m;
    };
    const int wx0 = wrap_coord(x0, w);
    const int wx1 = wrap_coord(x0 + 1, w);
    const int wy0 = wrap_coord(y0, h);
    const int wy1 = wrap_coord(y0 + 1, h);

    const auto& c00 = tex.pixels[static_cast<std::size_t>(wy0 * w + wx0)];
    const auto& c10 = tex.pixels[static_cast<std::size_t>(wy0 * w + wx1)];
    const auto& c01 = tex.pixels[static_cast<std::size_t>(wy1 * w + wx0)];
    const auto& c11 = tex.pixels[static_cast<std::size_t>(wy1 * w + wx1)];

    // If any corner is color-key black (0,0,0), fall back to nearest so decals don't bleed black fringes
    if ((c00.r == 0 && c00.g == 0 && c00.b == 0) ||
        (c10.r == 0 && c10.g == 0 && c10.b == 0) ||
        (c01.r == 0 && c01.g == 0 && c01.b == 0) ||
        (c11.r == 0 && c11.g == 0 && c11.b == 0)) {
        return sample_texture_nearest(tex, u_norm, v_norm);
    }

    const float w00 = (1.0f - tx) * (1.0f - ty);
    const float w10 = tx * (1.0f - ty);
    const float w01 = (1.0f - tx) * ty;
    const float w11 = tx * ty;

    return {
        static_cast<std::uint8_t>(std::clamp(c00.r * w00 + c10.r * w10 + c01.r * w01 + c11.r * w11, 0.0f, 255.0f)),
        static_cast<std::uint8_t>(std::clamp(c00.g * w00 + c10.g * w10 + c01.g * w01 + c11.g * w11, 0.0f, 255.0f)),
        static_cast<std::uint8_t>(std::clamp(c00.b * w00 + c10.b * w10 + c01.b * w01 + c11.b * w11, 0.0f, 255.0f))
    };
}

} // namespace

// ============================================================================
// 1. Edge Interpolator & 2D Sutherland-Hodgman Clipper (0x100266f0 & 0x10064eb0)
// ============================================================================

C3dVertex interpolate_clip_edge(
    int axis,
    const C3dVertex& v_start,
    float clip_val,
    const C3dVertex& v_end,
    std::uint32_t interp_flags) noexcept {
    C3dVertex out{};
    float t = 0.0f;
    if (axis == 1) {
        const float denom = v_end.x - v_start.x;
        t = (std::abs(denom) > 1e-7f) ? ((clip_val - v_start.x) / denom) : 0.0f;
        out.x = clip_val;
        out.y = (v_end.y - v_start.y) * t + v_start.y;
    } else {
        const float denom = v_end.y - v_start.y;
        t = (std::abs(denom) > 1e-7f) ? ((clip_val - v_start.y) / denom) : 0.0f;
        out.y = clip_val;
        out.x = (v_end.x - v_start.x) * t + v_start.x;
    }
    // Linearly interpolate depth Z alongside screen coordinates
    out.z = (v_end.z - v_start.z) * t + v_start.z;

    if ((interp_flags & InterpFlags::W) != 0) {
        out.w = (v_end.w - v_start.w) * t + v_start.w;
    } else {
        out.w = v_start.w;
    }

    if ((interp_flags & InterpFlags::Rgb) == 0) {
        out.r = v_start.r;
        out.g = v_start.g;
        out.b = v_start.b;
    } else {
        out.r = (v_end.r - v_start.r) * t + v_start.r;
        out.g = (v_end.g - v_start.g) * t + v_start.g;
        out.b = (v_end.b - v_start.b) * t + v_start.b;
    }

    if ((interp_flags & InterpFlags::Alpha) != 0) {
        out.a = (v_end.a - v_start.a) * t + v_start.a;
    } else {
        out.a = v_start.a;
    }

    if ((interp_flags & InterpFlags::Uv) != 0) {
        out.s = (v_end.s - v_start.s) * t + v_start.s;
        out.t = (v_end.t - v_start.t) * t + v_start.t;
    } else {
        out.s = v_start.s;
        out.t = v_start.t;
    }

    return out;
}

std::vector<C3dVertex> clip_polygon_2d(
    std::span<const C3dVertex> vertices,
    float max_x,
    float max_y,
    std::uint32_t clip_mask,
    std::uint32_t interp_flags) {
    if (vertices.empty() || clip_mask == 0) {
        return std::vector<C3dVertex>(vertices.begin(), vertices.end());
    }

    std::vector<C3dVertex> current(vertices.begin(), vertices.end());
    std::vector<C3dVertex> next;
    next.reserve(vertices.size() + 8);

    // 1. Right plane (param_2 & 2): x <= max_x
    if ((clip_mask & ClipMask::Right) != 0) {
        next.clear();
        for (std::size_t i = 0; i < current.size(); ++i) {
            const auto& v1 = current[(i + current.size() - 1) % current.size()];
            const auto& v2 = current[i];
            if (v1.x <= max_x) {
                next.push_back(v1);
            }
            if ((v1.x <= max_x && v2.x > max_x) || (v1.x > max_x && v2.x <= max_x)) {
                next.push_back(interpolate_clip_edge(1, v2, max_x, v1, interp_flags));
            }
        }
        current.swap(next);
        if (current.empty()) return {};
    }

    // 2. Top plane (param_2 & 4): y >= 0.0f
    if ((clip_mask & ClipMask::Top) != 0) {
        next.clear();
        for (std::size_t i = 0; i < current.size(); ++i) {
            const auto& v1 = current[(i + current.size() - 1) % current.size()];
            const auto& v2 = current[i];
            if (v1.y >= 0.0f) {
                next.push_back(v1);
            }
            if ((v1.y >= 0.0f && v2.y < 0.0f) || (v1.y < 0.0f && v2.y >= 0.0f)) {
                next.push_back(interpolate_clip_edge(2, v2, 0.0f, v1, interp_flags));
            }
        }
        current.swap(next);
        if (current.empty()) return {};
    }

    // 3. Left plane (param_2 & 1): x >= 0.0f
    if ((clip_mask & ClipMask::Left) != 0) {
        next.clear();
        for (std::size_t i = 0; i < current.size(); ++i) {
            const auto& v1 = current[(i + current.size() - 1) % current.size()];
            const auto& v2 = current[i];
            if (v1.x >= 0.0f) {
                next.push_back(v1);
            }
            if ((v1.x >= 0.0f && v2.x < 0.0f) || (v1.x < 0.0f && v2.x >= 0.0f)) {
                next.push_back(interpolate_clip_edge(1, v2, 0.0f, v1, interp_flags));
            }
        }
        current.swap(next);
        if (current.empty()) return {};
    }

    // 4. Bottom plane (param_2 & 8): y <= max_y
    if ((clip_mask & ClipMask::Bottom) != 0) {
        next.clear();
        for (std::size_t i = 0; i < current.size(); ++i) {
            const auto& v1 = current[(i + current.size() - 1) % current.size()];
            const auto& v2 = current[i];
            if (v1.y <= max_y) {
                next.push_back(v1);
            }
            if ((v1.y <= max_y && v2.y > max_y) || (v1.y > max_y && v2.y <= max_y)) {
                next.push_back(interpolate_clip_edge(2, v2, max_y, v1, interp_flags));
            }
        }
        current.swap(next);
        if (current.empty()) return {};
    }

    return current;
}

// ============================================================================
// 2. UV Center Rotation & Mipmap Downsampler (0x1002bcd0 & 0x100643b0)
// ============================================================================

void rotate_uv_center(float& u, float& v, float cos_theta, float sin_theta) noexcept {
    const float u0 = u - 0.5f;
    const float v0 = v - 0.5f;
    u = (cos_theta * u0 - sin_theta * v0) + 0.5f;
    v = (v0 * cos_theta + u0 * sin_theta) + 0.5f;
}

std::vector<std::uint16_t> downsample_rgb555_mipmap(
    std::span<const std::uint16_t> src,
    std::uint8_t target_log2_size) {
    if (target_log2_size > 10) {
        throw std::invalid_argument("target_log2_size exceeds maximum mipmap dimension");
    }
    const std::size_t src_dim = 1u << (target_log2_size + 1u);
    const std::size_t dst_dim = 1u << target_log2_size;
    if (src.size() < src_dim * src_dim) {
        throw std::runtime_error("source buffer too small for 2x2 RGB555 mipmap downsample");
    }

    std::vector<std::uint16_t> dst(dst_dim * dst_dim);
    std::size_t dst_idx = 0;
    for (std::size_t y = 0; y < dst_dim; ++y) {
        const std::size_t row0 = (y * 2u) * src_dim;
        const std::size_t row1 = (y * 2u + 1u) * src_dim;
        for (std::size_t x = 0; x < dst_dim; ++x) {
            const std::uint16_t u1 = src[row0 + x * 2u];
            const std::uint16_t u2 = src[row0 + x * 2u + 1u];
            const std::uint16_t u3 = src[row1 + x * 2u];
            const std::uint16_t u4 = src[row1 + x * 2u + 1u];

            // Exact bit-level formula from FUN_100643b0 (0x100643b0):
            const std::uint8_t r_sum = static_cast<std::uint8_t>(
                (((u2 >> 10) & 0x1f) + ((u1 >> 10) & 0x1f) +
                 ((u3 >> 10) & 0x1f) + ((u4 >> 10) & 0x1f)) | 0x83u);
            const std::uint8_t g_sum = static_cast<std::uint8_t>(
                ((u2 >> 5) & 0x1f) + ((u1 >> 5) & 0x1f) +
                ((u3 >> 5) & 0x1f) + ((u4 >> 5) & 0x1f));
            const std::uint8_t b_sum = static_cast<std::uint8_t>(
                (u2 & 0x1f) + (u1 & 0x1f) + (u3 & 0x1f) + (u4 & 0x1f));

            dst[dst_idx++] = static_cast<std::uint16_t>(
                (static_cast<std::uint16_t>(r_sum >> 2) << 10) |
                (static_cast<std::uint16_t>(g_sum >> 2) << 5) |
                static_cast<std::uint16_t>(b_sum >> 2));
        }
    }
    return dst;
}

PaletteFloatTable build_palette_float_table(const Palette& pal) noexcept {
    PaletteFloatTable table{};
    for (std::size_t i = 0; i < 256; ++i) {
        // decode_pal expands 6-bit (0..63) to 8-bit; FUN_10063d50 uses (c6 << 2) = c8 & 0xfc.
        table.rgb[i * 3 + 0] = static_cast<float>(pal.colors[i].r & 0xfcu);
        table.rgb[i * 3 + 1] = static_cast<float>(pal.colors[i].g & 0xfcu);
        table.rgb[i * 3 + 2] = static_cast<float>(pal.colors[i].b & 0xfcu);
    }
    return table;
}

RgbColor PaletteFloatTable::lookup(std::uint8_t index, float shade) const noexcept {
    const float s = std::clamp(shade, 0.0f, 1.0f);
    const std::size_t base = static_cast<std::size_t>(index) * 3u;
    return {
        static_cast<std::uint8_t>(std::clamp(rgb[base + 0] * s, 0.0f, 255.0f)),
        static_cast<std::uint8_t>(std::clamp(rgb[base + 1] * s, 0.0f, 255.0f)),
        static_cast<std::uint8_t>(std::clamp(rgb[base + 2] * s, 0.0f, 255.0f))
    };
}

// ============================================================================
// 3. SceneMaterialContext Resolution & Loading
// ============================================================================

const Image* SceneMaterialContext::resolve_binding_image(int binding) const noexcept {
    if (binding < 0 || binding >= static_cast<int>(TextureTable::capacity)) {
        return nullptr;
    }
    const auto img_id = texture_table.image_id(binding);
    if (!img_id) return nullptr;
    const auto it = cel_images.find(*img_id);
    return (it != cel_images.end()) ? &it->second : nullptr;
}

RgbColor SceneMaterialContext::resolve_mode15_color(int binding) const noexcept {
    if (binding >= 0 && binding < static_cast<int>(TextureTable::capacity)) {
        if (const auto img_id = texture_table.image_id(binding)) {
            const auto it = cel_average_colors.find(*img_id);
            if (it != cel_average_colors.end()) return it->second;
        }
    }
    return {140, 145, 150};
}

SceneMaterialContext load_scene_materials(
    const Project& project,
    const Entry* bwd_entry) {
    SceneMaterialContext ctx;

    // Initialize default fallback greyscale/mech palette in case no PAL exists in a minimal test fixture
    for (std::size_t i = 0; i < 256; ++i) {
        const auto v = static_cast<std::uint8_t>(i);
        ctx.palette.colors[i] = {v, v, v};
    }

    // 1. Load first available PAL (preferring GEN.COL or MW2.COL) and LUMA (STANDARD.TBL)
    const Entry* chosen_pal = nullptr;
    for (const auto& entry : project.entries()) {
        if (entry.category == "PAL") {
            const auto up = uppercase_str(entry.filename);
            if (!chosen_pal || up == "GEN.COL" || up == "MW2.COL" || up == "MPL1_00.COL") {
                chosen_pal = &entry;
                if (up == "GEN.COL") break;
            }
        }
    }
    if (chosen_pal) {
        try {
            ctx.palette = decode_pal(project.data(*chosen_pal));
        } catch (...) {}
    }
    ctx.palette_floats = build_palette_float_table(ctx.palette);

    for (const auto& entry : project.entries()) {
        if (entry.category == "LUMA" && uppercase_str(entry.filename) == "STANDARD.TBL") {
            try {
                ctx.luma_table = parse_luma_table(project.data(entry), entry.filename);
            } catch (...) {}
            break;
        }
    }

    // 2. Populate TextureTable from bwd_entry (if provided) and fallback *MAP1.BWD / MW2_XPL1.BWD libraries
    // The first table (the world's, INCLs included) is kept whole: its BMPJ groups, BSEC
    // periods and BMEN modes animate (FUN_1002c150). Later tables only fill bindings that
    // are still empty, each as a one-frame group taken from the top.
    bool adopted = false;
    int free_group = static_cast<int>(TextureTable::capacity) - 1;
    const auto merge = [&](const TextureTable& sub_table) {
        if (!adopted) {
            ctx.texture_table = sub_table;
            adopted = true;
            return;
        }
        for (int b = 0; b < static_cast<int>(TextureTable::capacity); ++b) {
            const auto img_id = sub_table.image_id(b);
            if (!img_id || ctx.texture_table.image_id(b).has_value()) continue;
            while (free_group >= 0 && ctx.texture_table.group(free_group)[0] > 0) --free_group;
            if (free_group < 0) return;
            ctx.texture_table.add_frame(*img_id, free_group);
            ctx.texture_table.bind(b, free_group--);
        }
    };
    auto try_merge_bwd = [&](const Entry& e) {
        try {
            BwdWalkOptions walk_opts{};
            merge(load_texture_table_recursive(project, e, walk_opts));
        } catch (...) {
            try {
                merge(load_texture_table(project, e));
            } catch (...) {}
        }
    };

    if (bwd_entry && bwd_entry->category == "BWD") {
        try_merge_bwd(*bwd_entry);
        if (bwd_entry->name.size() >= 4) {
            const auto prefix = uppercase_str(bwd_entry->name.substr(0, 4));
            const auto target_map = prefix + "MAP1.BWD";
            for (const auto& entry : project.entries()) {
                if (entry.category == "BWD" && uppercase_str(entry.filename) == target_map) {
                    try_merge_bwd(entry);
                    break;
                }
            }
        }
    }

    // If static mech texture slots (256..511) are not yet populated, load TNWFMAP1.BWD (Timber Wolf map)
    // and any matching *MAP1.BWD so standalone mechs (e.g. TIMBRWLF.BWD) and .WTB parts have their real .555 textures!
    if (!ctx.texture_table.image_id(256).has_value()) {
        for (const auto& entry : project.entries()) {
            if (entry.category == "BWD") {
                const auto up = uppercase_str(entry.filename);
                if (up == "TNWFMAP1.BWD" || up == "MW2_XPL1.BWD" || up == "MW2_MAP1.BWD" || up == "MW2_MAP2.BWD") {
                    try_merge_bwd(entry);
                }
            }
        }
    }

    // 3. Decode all CEL (.555) images referenced by active bindings in ctx.texture_table
    std::unordered_map<std::uint16_t, const Entry*> cel_entries;
    for (const auto& entry : project.entries()) {
        if (entry.category == "CEL") {
            cel_entries.emplace(entry.id, &entry);
        }
    }

    // Every frame of a bound group, so animated bindings can switch frames (their mode-15
    // average, FUN_1002c880 per frame, follows the current image).
    for (int b = 0; b < static_cast<int>(TextureTable::capacity); ++b) {
        const auto& binding = ctx.texture_table.binding(b);
        if (binding.group < 0) continue;
        for (const auto frame : ctx.texture_table.group(binding.group)) {
            if (frame < 1) break;
            const auto img_id = static_cast<std::uint16_t>(frame);
            if (ctx.cel_images.contains(img_id)) continue;
            const auto it = cel_entries.find(img_id);
            if (it == cel_entries.end()) continue;
            try {
                auto decoded = decode_cel(project.data(*it->second));
                ctx.cel_average_colors.emplace(img_id, compute_average_color(decoded));
                ctx.cel_images.emplace(img_id, std::move(decoded));
            } catch (...) {}
        }
    }

    return ctx;
}

// ============================================================================
// 4. SoftwareFramebuffer & Z-Buffered Perspective-Correct Triangle Rasterizer
// ============================================================================

SoftwareFramebuffer::SoftwareFramebuffer(int width, int height)
    : width_(std::max(1, width)),
      height_(std::max(1, height)),
      rgb_(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_) * 3u, 0),
      zbuffer_(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_),
               std::numeric_limits<float>::infinity()) {}

void SoftwareFramebuffer::clear(std::uint8_t r, std::uint8_t g, std::uint8_t b) noexcept {
    const std::size_t count = static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_);
    for (std::size_t i = 0; i < count; ++i) {
        rgb_[i * 3 + 0] = r;
        rgb_[i * 3 + 1] = g;
        rgb_[i * 3 + 2] = b;
        zbuffer_[i] = std::numeric_limits<float>::infinity();
    }
}

void SoftwareFramebuffer::clear_depth() noexcept {
    std::fill(zbuffer_.begin(), zbuffer_.end(), std::numeric_limits<float>::infinity());
}

void SoftwareFramebuffer::set_pixel(int x, int y, std::uint8_t r, std::uint8_t g, std::uint8_t b) noexcept {
    if (x < 0 || x >= width_ || y < 0 || y >= height_) return;
    const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) +
                             static_cast<std::size_t>(x)) * 3u;
    rgb_[idx + 0] = r;
    rgb_[idx + 1] = g;
    rgb_[idx + 2] = b;
}

RgbColor SoftwareFramebuffer::get_pixel(int x, int y) const noexcept {
    if (x < 0 || x >= width_ || y < 0 || y >= height_) return {0, 0, 0};
    const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) +
                             static_cast<std::size_t>(x)) * 3u;
    return {rgb_[idx + 0], rgb_[idx + 1], rgb_[idx + 2]};
}

void SoftwareFramebuffer::draw_line(
    float x0, float y0, float x1, float y1,
    std::uint8_t r, std::uint8_t g, std::uint8_t b) noexcept {
    int ix0 = static_cast<int>(std::lround(x0));
    int iy0 = static_cast<int>(std::lround(y0));
    const int ix1 = static_cast<int>(std::lround(x1));
    const int iy1 = static_cast<int>(std::lround(y1));

    const int dx = std::abs(ix1 - ix0);
    const int sx = ix0 < ix1 ? 1 : -1;
    const int dy = -std::abs(iy1 - iy0);
    const int sy = iy0 < iy1 ? 1 : -1;
    int err = dx + dy;

    for (int steps = 0; steps <= dx - dy + 2; ++steps) {
        set_pixel(ix0, iy0, r, g, b);
        if (ix0 == ix1 && iy0 == iy1) break;
        const int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            ix0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            iy0 += sy;
        }
    }
}

void SoftwareFramebuffer::rasterize_triangle(
    const C3dVertex& v0,
    const C3dVertex& v1,
    const C3dVertex& v2,
    const Image* texture,
    bool perspective_uv,
    bool bilinear_filter,
    bool color_key_black,
    bool alpha_blend) noexcept {
    // Compute signed 2x triangle area via 2D edge function
    const float area = (v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x);
    if (std::abs(area) < 1e-5f) return;
    const float inv_area = 1.0f / area;

    const int min_x = std::clamp(static_cast<int>(std::floor(std::min({v0.x, v1.x, v2.x}))), 0, width_ - 1);
    const int max_x = std::clamp(static_cast<int>(std::ceil(std::max({v0.x, v1.x, v2.x}))), 0, width_ - 1);
    const int min_y = std::clamp(static_cast<int>(std::floor(std::min({v0.y, v1.y, v2.y}))), 0, height_ - 1);
    const int max_y = std::clamp(static_cast<int>(std::ceil(std::max({v0.y, v1.y, v2.y}))), 0, height_ - 1);

    for (int py = min_y; py <= max_y; ++py) {
        const float fy = static_cast<float>(py) + 0.5f;
        for (int px = min_x; px <= max_x; ++px) {
            const float fx = static_cast<float>(px) + 0.5f;

            // Barycentric coordinates
            const float w0 = ((v1.x - fx) * (v2.y - fy) - (v1.y - fy) * (v2.x - fx)) * inv_area;
            const float w1 = ((v2.x - fx) * (v0.y - fy) - (v2.y - fy) * (v0.x - fx)) * inv_area;
            const float w2 = 1.0f - w0 - w1;
            if (w0 < -1e-5f || w1 < -1e-5f || w2 < -1e-5f) continue;

            const float w_interp = w0 * v0.w + w1 * v1.w + w2 * v2.w;
            const float z_depth = (perspective_uv && w_interp > 1e-7f)
                ? (1.0f / w_interp)
                : (w0 * v0.z + w1 * v1.z + w2 * v2.z);

            const std::size_t pix_idx = static_cast<std::size_t>(py) * static_cast<std::size_t>(width_) +
                                        static_cast<std::size_t>(px);

            // Depth buffer test (slightly bias decal / color-keyed polygons so insignias win coplanar ties)
            const float depth_bias = color_key_black ? -1e-3f : 0.0f;
            if (depth_test_ && z_depth + depth_bias > zbuffer_[pix_idx]) continue;

            // Interpolate Gouraud lighting / vertex color [0..255]
            const float r_shade = std::clamp(w0 * v0.r + w1 * v1.r + w2 * v2.r, 0.0f, 255.0f);
            const float g_shade = std::clamp(w0 * v0.g + w1 * v1.g + w2 * v2.g, 0.0f, 255.0f);
            const float b_shade = std::clamp(w0 * v0.b + w1 * v1.b + w2 * v2.b, 0.0f, 255.0f);

            std::uint8_t out_r = static_cast<std::uint8_t>(r_shade);
            std::uint8_t out_g = static_cast<std::uint8_t>(g_shade);
            std::uint8_t out_b = static_cast<std::uint8_t>(b_shade);

            if (texture && !texture->pixels.empty()) {
                const float s_interp = w0 * v0.s + w1 * v1.s + w2 * v2.s;
                const float t_interp = w0 * v0.t + w1 * v1.t + w2 * v2.t;
                const float u_norm = (perspective_uv && std::abs(w_interp) > 1e-8f)
                    ? (s_interp / w_interp)
                    : s_interp;
                const float v_norm = (perspective_uv && std::abs(w_interp) > 1e-8f)
                    ? (t_interp / w_interp)
                    : t_interp;

                const RgbColor texel = bilinear_filter
                    ? sample_texture_bilinear(*texture, u_norm, v_norm)
                    : sample_texture_nearest(*texture, u_norm, v_norm);

                // Mode 6 & Mode 10 (DAT_10182534 = 1): 1-bit color-key transparency on black (0, 0, 0)
                if (color_key_black && texel.r == 0 && texel.g == 0 && texel.b == 0) {
                    continue;
                }

                // Modulate texture RGB by vertex shade (C3D_ERS_TMAP_LIGHT = 1 in FUN_100649e0 / FUN_10064b60)
                out_r = static_cast<std::uint8_t>(std::clamp((texel.r * r_shade) * (1.0f / 255.0f), 0.0f, 255.0f));
                out_g = static_cast<std::uint8_t>(std::clamp((texel.g * g_shade) * (1.0f / 255.0f), 0.0f, 255.0f));
                out_b = static_cast<std::uint8_t>(std::clamp((texel.b * b_shade) * (1.0f / 255.0f), 0.0f, 255.0f));
            }

            const std::size_t rgb_idx = pix_idx * 3u;
            if (alpha_blend) {
                const float alpha = std::clamp((w0 * v0.a + w1 * v1.a + w2 * v2.a) * (1.0f / 255.0f), 0.0f, 1.0f);
                const float inv_a = 1.0f - alpha;
                rgb_[rgb_idx + 0] = static_cast<std::uint8_t>(out_r * alpha + rgb_[rgb_idx + 0] * inv_a);
                rgb_[rgb_idx + 1] = static_cast<std::uint8_t>(out_g * alpha + rgb_[rgb_idx + 1] * inv_a);
                rgb_[rgb_idx + 2] = static_cast<std::uint8_t>(out_b * alpha + rgb_[rgb_idx + 2] * inv_a);
                zbuffer_[pix_idx] = z_depth + depth_bias;
            } else {
                rgb_[rgb_idx + 0] = out_r;
                rgb_[rgb_idx + 1] = out_g;
                rgb_[rgb_idx + 2] = out_b;
                zbuffer_[pix_idx] = z_depth + depth_bias;
            }
        }
    }
}

void SoftwareFramebuffer::rasterize_polygon(
    std::uint16_t face_attr,
    std::span<const RasterVertex3D> poly_verts,
    float focal_length,
    const SceneMaterialContext& materials,
    bool enable_lighting,
    float near_z, bool force_affine_textures) {
    if (poly_verts.size() < 2) return;

    const std::uint16_t mode = face_attr >> 12;
    if (mode == 3) {
        rasterize_sprite(face_attr, poly_verts, focal_length, materials, near_z);
        return;
    }

    // 1. Near-plane clipping in camera space (cam_z >= near_z)
    std::vector<RasterVertex3D> cam_clipped;
    cam_clipped.reserve(poly_verts.size() + 2);
    for (std::size_t i = 0; i < poly_verts.size(); ++i) {
        const auto& v1 = poly_verts[i];
        const auto& v2 = poly_verts[(i + 1) % poly_verts.size()];
        const bool in1 = v1.cam_z >= near_z;
        const bool in2 = v2.cam_z >= near_z;
        if (in1) {
            cam_clipped.push_back(v1);
        }
        if (in1 != in2) {
            const float t = (near_z - v1.cam_z) / (v2.cam_z - v1.cam_z);
            RasterVertex3D mid{};
            mid.cam_x = v1.cam_x + t * (v2.cam_x - v1.cam_x);
            mid.cam_y = v1.cam_y + t * (v2.cam_y - v1.cam_y);
            mid.cam_z = near_z;
            mid.u = v1.u + t * (v2.u - v1.u);
            mid.v = v1.v + t * (v2.v - v1.v);
            mid.shade = v1.shade + t * (v2.shade - v1.shade);
            mid.vertex_color = {
                static_cast<std::uint8_t>(v1.vertex_color.r + t * (v2.vertex_color.r - v1.vertex_color.r)),
                static_cast<std::uint8_t>(v1.vertex_color.g + t * (v2.vertex_color.g - v1.vertex_color.g)),
                static_cast<std::uint8_t>(v1.vertex_color.b + t * (v2.vertex_color.b - v1.vertex_color.b))
            };
            cam_clipped.push_back(mid);
        }
    }

    if (mode == 2) {
        if (cam_clipped.size() < 2) return;
    } else if (cam_clipped.size() < 3) {
        return;
    }

    // FUN_1002e820 stores integer viewport centers before converting to float.
    const float half_w = static_cast<float>(width_ / 2);
    const float half_h = static_cast<float>(height_ / 2);
    std::vector<std::array<float, 2>> screen;
    screen.reserve(cam_clipped.size());
    for (const auto& cv : cam_clipped)
        screen.push_back({half_w + focal_length * (cv.cam_x / cv.cam_z), half_h - focal_length * (cv.cam_y / cv.cam_z)});
    // Preserve the main view's existing texture behavior. The recovered
    // affine keyed-mode correction is scoped to the radar/map port.
    rasterize_screen_polygon(face_attr, cam_clipped, screen, materials, enable_lighting, false, force_affine_textures);
}

void SoftwareFramebuffer::rasterize_sprite(std::uint16_t face_attr, std::span<const RasterVertex3D> verts,
    float focal_length, const SceneMaterialContext& materials, float near_z) {
    // FUN_1002a530((attr & 0xff0) >> 4, n, verts, -1, 0, clip): the vertex whose u and v are
    // both zero is A, the one with u zero and v nonzero is B, and a negative v among the
    // others mirrors the sprite. The quad is the screen square standing on A..B, half its
    // length to each side, with the UVs of 0x10182740 ((0,0) (1,0) (1,1) (0,1), u swapped in
    // pairs when mirrored), drawn by FUN_1002bd20(binding, 4, quad, -1, 1, 0, clip, 1):
    // the binding as given, affine, unlit, filtered, and (FUN_100649e0's flag 2, texture op 3)
    // with the texel alpha mask. The original leaves the corners' depth unset; the port
    // gives A's corners A's depth and B's corners B's.
    if (verts.size() < 2) return;
    const RasterVertex3D* a = nullptr;
    const RasterVertex3D* b = nullptr;
    bool mirror = false;
    for (std::size_t i = 0; i < verts.size() && i < 3; ++i) {
        const auto& v = verts[i];
        if (std::abs(v.u) >= 1e-7f) {
            if (std::signbit(v.v)) mirror = true;
        } else if (std::abs(v.v) < 1e-7f) {
            a = &v;
        } else {
            b = &v;
            if (std::signbit(v.v)) mirror = true;
        }
    }
    if (!a || !b || a->cam_z < near_z || b->cam_z < near_z) return;
    const float half_w = static_cast<float>(width_ / 2);
    const float half_h = static_cast<float>(height_ / 2);
    const auto project = [&](const RasterVertex3D& v) {
        return std::array<float, 2>{static_cast<float>(static_cast<int>(half_w + focal_length * (v.cam_x / v.cam_z))),
                                    static_cast<float>(static_cast<int>(half_h - focal_length * (v.cam_y / v.cam_z)))};
    };
    const auto pa = project(*a), pb = project(*b);
    const float hy = static_cast<float>(static_cast<int>(pb[1] - pa[1]) >> 1);
    const float hx = static_cast<float>(static_cast<int>(pb[0] - pa[0]) >> 1);
    const std::array<std::array<float, 2>, 4> corners{{
        {pa[0] - hy, pa[1] + hx}, {pa[0] + hy, pa[1] - hx}, {pb[0] + hy, pb[1] - hx}, {pb[0] - hy, pb[1] + hx}}};
    static constexpr std::array<std::array<float, 2>, 4> kUv{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}}; // 0x10182740
    const Image* tex = materials.resolve_binding_image(static_cast<int>((face_attr & 0x0ff0u) >> 4));
    if (!tex) return;
    std::vector<C3dVertex> quad;
    for (std::size_t i = 0; i < 4; ++i) {
        C3dVertex sv{};
        sv.x = corners[i][0];
        sv.y = corners[i][1];
        sv.z = i < 2 ? a->cam_z : b->cam_z;
        sv.w = 1.0f;
        sv.s = kUv[mirror ? i ^ 1 : i][0];
        sv.t = kUv[i][1];
        sv.r = sv.g = sv.b = 255.0f;
        sv.a = 255.0f;
        quad.push_back(sv);
    }
    const auto clipped = clip_polygon_2d(quad, static_cast<float>(width_ - 1), static_cast<float>(height_ - 1),
                                         ClipMask::All, InterpFlags::TexturedDefault);
    for (std::size_t k = 1; k + 1 < clipped.size(); ++k)
        rasterize_triangle(clipped[0], clipped[k], clipped[k + 1], tex, false, materials.texture_filter, true, false);
}

void SoftwareFramebuffer::rasterize_screen_polygon(
    std::uint16_t face_attr,
    std::span<const RasterVertex3D> cam_clipped,
    std::span<const std::array<float, 2>> screen,
    const SceneMaterialContext& materials,
    bool enable_lighting, bool native_affine_keyed_modes, bool force_affine_textures) {
    if (cam_clipped.size() != screen.size() || cam_clipped.size() < 2) return;
    const std::uint16_t mode = face_attr >> 12;
    const std::uint8_t low_byte = static_cast<std::uint8_t>(face_attr & 0xffu);
    const std::uint16_t light_nib = (face_attr >> 8) & 0x0fu;
    if (mode != 2 && cam_clipped.size() < 3) return;
    const float max_x = static_cast<float>(width_ - 1);
    const float max_y = static_cast<float>(height_ - 1);

    // 2. Mode 2: Wireframe / Line Loop (FUN_10027140 -> FUN_10064d30)
    if (mode == 2) {
        const RgbColor pal_col = materials.palette_floats.lookup(low_byte, 1.0f);
        std::vector<C3dVertex> screen_verts;
        screen_verts.reserve(cam_clipped.size());
        for (std::size_t i = 0; i < cam_clipped.size(); ++i) {
            C3dVertex sv{};
            sv.x = screen[i][0];
            sv.y = screen[i][1];
            sv.z = 1.0f;
            sv.r = static_cast<float>(pal_col.r);
            sv.g = static_cast<float>(pal_col.g);
            sv.b = static_cast<float>(pal_col.b);
            sv.a = 255.0f;
            screen_verts.push_back(sv);
        }
        auto clipped_2d = clip_polygon_2d(screen_verts, max_x, max_y, ClipMask::All, InterpFlags::None);
        if (clipped_2d.size() >= 2) {
            for (std::size_t i = 0; i < clipped_2d.size(); ++i) {
                const auto& a = clipped_2d[i];
                const auto& b = clipped_2d[(i + 1) % clipped_2d.size()];
                draw_line(a.x, a.y, b.x, b.y, pal_col.r, pal_col.g, pal_col.b);
            }
        }
        return;
    }

    // 3. Modes 0, 1, 4, 15: Untextured Solid / Gouraud Polygons
    //    (FUN_10026f90 for Modes 0/1, FUN_10027070 for Mode 4, FUN_1002c5e0+FUN_10026ef0 for Mode 15)
    if (mode == 0 || mode == 1 || mode == 4 || mode == 15) {
        std::uint8_t pal_idx = low_byte;
        if (mode == 1) {
            // FUN_10026b30 line: FUN_10026f90(param_1, param_2, (param_3 & 0xff) | 0xf, param_4, 1)
            pal_idx = static_cast<std::uint8_t>(low_byte | 0x0fu);
        }
        RgbColor base_col = (mode == 15)
            ? materials.resolve_mode15_color(static_cast<int>(low_byte) + 256)
            : materials.palette_floats.lookup(pal_idx, 1.0f);

        std::vector<C3dVertex> screen_verts;
        screen_verts.reserve(cam_clipped.size());
        for (std::size_t i = 0; i < cam_clipped.size(); ++i) {
            const auto& cv = cam_clipped[i];
            C3dVertex sv{};
            sv.x = screen[i][0];
            sv.y = screen[i][1];
            sv.z = cv.cam_z;
            sv.w = 1.0f / cv.cam_z;
            float shade = (enable_lighting && mode != 0) ? std::clamp(cv.shade, 0.0f, 1.0f) : 1.0f;
            RgbColor color = base_col;
            if (mode == 4) {
                // FUN_10027070 ignores the face color byte: each vertex carries the RGB its
                // Gouraud faces set (FUN_1003fce0), times the light unless 0 < u < 48.
                color = cv.vertex_color;
                if (cv.u > 0.0f && cv.u < 48.0f) shade = 1.0f;
            }
            sv.r = static_cast<float>(color.r) * shade;
            sv.g = static_cast<float>(color.g) * shade;
            sv.b = static_cast<float>(color.b) * shade;
            sv.a = 255.0f;
            screen_verts.push_back(sv);
        }

        const std::uint32_t interp = (mode == 0) ? InterpFlags::W : (InterpFlags::Rgb | InterpFlags::W);
        auto clipped_2d = clip_polygon_2d(screen_verts, max_x, max_y, ClipMask::All, interp);
        if (clipped_2d.size() < 3) return;

        // Fan triangulation matching FUN_10063eb0: (v[0], v[k+1], v[k+2])
        for (std::size_t k = 1; k + 1 < clipped_2d.size(); ++k) {
            rasterize_triangle(clipped_2d[0], clipped_2d[k], clipped_2d[k + 1],
                               nullptr, true, false, false, false);
        }
        return;
    }

    // 4. Modes 3, 5, 6, 7, 8, 9, 10, 11: Textured Polygons (FUN_1002bd20 at 0x1002bd20)
    const int binding = (mode == 3)
        ? static_cast<int>((face_attr & 0x0ff0u) >> 4)
        : (static_cast<int>(low_byte) + 256);
    const Image* tex = materials.resolve_binding_image(binding);

    const float tex_w = (tex && tex->width > 0) ? static_cast<float>(tex->width) : 64.0f;
    const float tex_h = (tex && tex->height > 0) ? static_cast<float>(tex->height) : 64.0f;

    // Determine exact FUN_1002bd20 flags from mode:
    // param_6: 1 for Modes 5, 6, 9, 10, 11; 0 for Modes 3, 7, 8. The w = +0x8c / depth path
    // needs param_6 and DAT_10182534 == 0, so Modes 6 and 10 (which set DAT_10182534 = 1
    // around the call) take w = 1. The texture-perspective option (0x10062a00 sets
    // DAT_10182534 = (value == 0)) is taken as on.
    // DAT_10182534 (color_key_black): 1 for Modes 6, 10
    // param_8 (1 for Modes 3, 8, 9, 10, 11) is not a filter: FUN_100649e0 turns it into flag 2,
    // ATI3DCIF state 10 = 3 (texel alpha), and FUN_1002a480 into its own texel-alpha bit.
    // Filtering is state 9 alone, set once from the Filter option (1: bilinear in the
    // driver's table) and never per draw, so it covers every textured mode.
    const bool color_key_black = (mode == 6 || mode == 10);
    const bool perspective_uv = !force_affine_textures && materials.texture_perspective && (mode == 5 || mode == 9 || mode == 11 ||
        (!native_affine_keyed_modes && color_key_black));
    const bool bilinear_filter = materials.texture_filter;
    const bool is_canopy_mode7 = (mode == 7);
    const bool unlit_mode = (!enable_lighting || mode == 8 || mode == 11 ||
                             (mode == 7 && light_nib > 0x0e));

    const float rad = materials.canopy_uv_angle_deg * 0.017453292f;
    const float cos_t = std::cos(rad);
    const float sin_t = std::sin(rad);

    // Fallback tint if texture is absent in a minimal synthetic test
    RgbColor fallback_tint{120, 130, 115};
    if (is_canopy_mode7 || binding == 396) {
        fallback_tint = {75, 165, 215};
    } else if (binding == 271 || binding == 276) {
        fallback_tint = {210, 150, 45};
    } else if (binding == 312) {
        fallback_tint = {85, 90, 92};
    }

    std::vector<C3dVertex> screen_verts;
    screen_verts.reserve(cam_clipped.size());
    for (std::size_t i = 0; i < cam_clipped.size(); ++i) {
        const auto& cv = cam_clipped[i];
        C3dVertex sv{};
        sv.x = screen[i][0];
        sv.y = screen[i][1];
        sv.z = cv.cam_z;

        float u_norm = cv.u / tex_w;
        float v_norm = cv.v / tex_h;

        // Mode 7 binding 0x8c (396): rotate UVs around (0.5, 0.5) via FUN_1002bcd0
        if (is_canopy_mode7 && low_byte == 0x8cu) {
            u_norm += materials.canopy_uv_pan;
            rotate_uv_center(u_norm, v_norm, cos_t, sin_t);
        }

        if (perspective_uv) {
            sv.w = 1.0f / cv.cam_z;
            sv.s = u_norm * sv.w;
            sv.t = v_norm * sv.w;
        } else {
            sv.w = 1.0f;
            sv.s = u_norm;
            sv.t = v_norm;
        }

        const float shade = unlit_mode ? 1.0f : std::clamp(cv.shade, 0.0f, 1.0f);
        if (materials.light_color_enabled) { // FUN_1002bd20: DAT_10094ce0..e8, no shade.
            sv.r = materials.light_color.r;
            sv.g = materials.light_color.g;
            sv.b = materials.light_color.b;
        } else if (tex) {
            sv.r = 255.0f * shade;
            sv.g = 255.0f * shade;
            sv.b = 255.0f * shade;
        } else {
            sv.r = static_cast<float>(fallback_tint.r) * shade;
            sv.g = static_cast<float>(fallback_tint.g) * shade;
            sv.b = static_cast<float>(fallback_tint.b) * shade;
        }
        sv.a = is_canopy_mode7 ? 210.0f : 255.0f;
        screen_verts.push_back(sv);
    }

    // Clip in 2D screen space via FUN_100266f0 with interp_flags = 0x0d (RGB | UV | W)
    auto clipped_2d = clip_polygon_2d(
        screen_verts, max_x, max_y, ClipMask::All, InterpFlags::TexturedDefault);
    if (clipped_2d.size() < 3) return;

    // Fan triangulation matching FUN_10063eb0: (v[0], v[k+1], v[k+2])
    for (std::size_t k = 1; k + 1 < clipped_2d.size(); ++k) {
        rasterize_triangle(
            clipped_2d[0],
            clipped_2d[k],
            clipped_2d[k + 1],
            tex,
            perspective_uv,
            bilinear_filter,
            color_key_black,
            is_canopy_mode7);
    }
}

} // namespace mech2
