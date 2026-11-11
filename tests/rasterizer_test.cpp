#include "mech2/rasterizer.hpp"
#include "mech2/scene.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>
#include <vector>

namespace {

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

bool approx(float a, float b, float eps = 1e-4f) {
    return std::abs(a - b) <= eps;
}

void test_c3d_vertex_and_clipper() {
    check(sizeof(mech2::C3dVertex) == 40, "C3dVertex must be 40 bytes (0x28)");

    // Test interpolate_clip_edge (FUN_10064eb0) on X axis (axis = 1)
    mech2::C3dVertex v_in{50.0f, 20.0f, 2.0f, 0.2f, 0.4f, 0.5f, 100.0f, 150.0f, 200.0f, 255.0f};
    mech2::C3dVertex v_out{150.0f, 120.0f, 4.0f, 0.8f, 1.0f, 0.25f, 200.0f, 50.0f, 100.0f, 128.0f};
    const auto mid = mech2::interpolate_clip_edge(
        1, v_in, 100.0f, v_out, mech2::InterpFlags::TexturedDefault | mech2::InterpFlags::Alpha);
    check(approx(mid.x, 100.0f), "interpolated x at clip boundary");
    check(approx(mid.y, 70.0f), "interpolated y at midpoint");
    check(approx(mid.s, 0.5f), "interpolated s at midpoint");
    check(approx(mid.t, 0.7f), "interpolated t at midpoint");
    check(approx(mid.w, 0.375f), "interpolated w at midpoint");
    check(approx(mid.r, 150.0f) && approx(mid.g, 100.0f) && approx(mid.b, 150.0f), "interpolated rgb");
    check(approx(mid.a, 191.5f), "interpolated alpha");

    // Test 2D Sutherland-Hodgman polygon clipper (FUN_100266f0) against [0, 100] x [0, 100]
    std::vector<mech2::C3dVertex> quad = {
        {-20.0f, -20.0f, 2.0f, 0.0f, 0.0f, 0.5f, 255.0f, 0.0f, 0.0f, 255.0f},
        {120.0f, -20.0f, 2.0f, 1.0f, 0.0f, 0.5f, 0.0f, 255.0f, 0.0f, 255.0f},
        {120.0f, 120.0f, 2.0f, 1.0f, 1.0f, 0.5f, 0.0f, 0.0f, 255.0f, 255.0f},
        {-20.0f, 120.0f, 2.0f, 0.0f, 1.0f, 0.5f, 255.0f, 255.0f, 0.0f, 255.0f}
    };
    const auto clipped = mech2::clip_polygon_2d(quad, 100.0f, 100.0f, mech2::ClipMask::All, mech2::InterpFlags::TexturedDefault);
    check(clipped.size() == 4, "clipped oversized quad should have 4 viewport corners");
    for (const auto& v : clipped) {
        check(v.x >= -1e-4f && v.x <= 100.0001f, "clipped x within [0, 100]");
        check(v.y >= -1e-4f && v.y <= 100.0001f, "clipped y within [0, 100]");
    }

    // Polygon completely outside viewport should clip to empty
    std::vector<mech2::C3dVertex> outside = {
        {-50.0f, -50.0f, 1.0f}, {-10.0f, -50.0f, 1.0f}, {-10.0f, -10.0f, 1.0f}
    };
    check(mech2::clip_polygon_2d(outside, 100.0f, 100.0f).empty(), "outside polygon clips to empty");
}

void test_uv_rotation_and_mipmap() {
    // Test rotate_uv_center (FUN_1002bcd0)
    float u = 1.0f, v = 0.5f;
    mech2::rotate_uv_center(u, v, 0.0f, 1.0f); // 90 deg rotation around (0.5, 0.5)
    check(approx(u, 0.5f) && approx(v, 1.0f), "90-degree UV rotation around (0.5, 0.5)");

    // Center (0.5, 0.5) is invariant under any rotation
    float cu = 0.5f, cv = 0.5f;
    mech2::rotate_uv_center(cu, cv, 0.70710678f, 0.70710678f);
    check(approx(cu, 0.5f) && approx(cv, 0.5f), "center point invariant under UV rotation");

    // Test downsample_rgb555_mipmap (FUN_100643b0)
    // 4x4 -> 2x2 (target_log2_size = 1)
    const std::uint16_t pure_red = static_cast<std::uint16_t>(31u << 10);
    const std::uint16_t pure_green = static_cast<std::uint16_t>(31u << 5);
    const std::uint16_t pure_blue = 31u;
    std::vector<std::uint16_t> src4x4(16, pure_red);
    src4x4[2] = pure_green; src4x4[3] = pure_green;
    src4x4[6] = pure_green; src4x4[7] = pure_green;
    src4x4[8] = pure_blue;  src4x4[9] = pure_blue;
    src4x4[12] = pure_blue; src4x4[13] = pure_blue;

    const auto mip2x2 = mech2::downsample_rgb555_mipmap(src4x4, 1);
    check(mip2x2.size() == 4, "4x4 mipmap downsamples to 2x2");
    // Top bit 15 is forced high via (| 0x83) >> 2 << 10 -> 0x8000
    check((mip2x2[0] & 0x8000u) != 0, "FUN_100643b0 forces bit 15 high");
    check(((mip2x2[0] >> 10) & 0x1fu) == 31u, "top-left 2x2 block preserves red=31");
    check(((mip2x2[1] >> 5) & 0x1fu) == 31u, "top-right 2x2 block preserves green=31");
    check((mip2x2[2] & 0x1fu) == 31u, "bottom-left 2x2 block preserves blue=31");

    const auto mip1x1 = mech2::downsample_rgb555_mipmap(mip2x2, 0);
    check(mip1x1.size() == 1, "2x2 mipmap downsamples to 1x1");
}

void test_software_rasterizer_modes() {
    mech2::SceneMaterialContext ctx;
    for (std::size_t i = 0; i < 256; ++i) {
        ctx.palette.colors[i] = {
            static_cast<std::uint8_t>((i * 3) & 0xff),
            static_cast<std::uint8_t>((i * 5) & 0xff),
            static_cast<std::uint8_t>((i * 7) & 0xff)
        };
    }
    ctx.palette_floats = mech2::build_palette_float_table(ctx.palette);

    // Create a synthetic 4x4 texture with a black (0,0,0) color-key pixel at (0,0) and bright cyan elsewhere
    mech2::Image tex;
    tex.width = 4;
    tex.height = 4;
    tex.pixels.assign(16, mech2::RgbColor{40, 200, 240});
    tex.pixels[0] = {0, 0, 0}; // Color-key transparent corner
    ctx.texture_table.add_frame(1, 0);
    ctx.texture_table.bind(256, 0); // Binding 256 (low_byte = 0)
    ctx.texture_table.bind(396, 0); // Binding 396 (low_byte = 0x8c canopy)
    ctx.cel_images[1] = tex;
    ctx.cel_average_colors[1] = {37, 187, 225};

    mech2::SoftwareFramebuffer fb(64, 64);
    fb.clear(10, 10, 10);

    // 1. Mode 5 (0x5000): Perspective-correct textured quad at cam_z = 2.0f
    std::vector<mech2::RasterVertex3D> quad_far = {
        {-0.8f,  0.8f, 2.0f, 0.0f, 0.0f, 1.0f},
        { 0.8f,  0.8f, 2.0f, 4.0f, 0.0f, 1.0f},
        { 0.8f, -0.8f, 2.0f, 4.0f, 4.0f, 1.0f},
        {-0.8f, -0.8f, 2.0f, 0.0f, 4.0f, 1.0f}
    };
    fb.rasterize_polygon(0x5000, quad_far, 32.0f, ctx, true);
    const auto center_far = fb.get_pixel(32, 32);
    check(center_far.b > 150 && center_far.g > 120, "Mode 5 textured quad wrote cyan texels at center");
    check(fb.zbuffer()[32 * 64 + 32] < 2.5f, "Z-buffer updated by Mode 5 quad");

    // 2. Z-buffer occlusion test: a farther polygon at cam_z = 5.0f must NOT overwrite center pixel
    mech2::Palette red_pal{};
    red_pal.colors[10] = {252, 0, 0};
    ctx.palette_floats = mech2::build_palette_float_table(red_pal);
    std::vector<mech2::RasterVertex3D> quad_occluded = {
        {-0.8f,  0.8f, 5.0f, 0.0f, 0.0f, 1.0f},
        { 0.8f,  0.8f, 5.0f, 4.0f, 0.0f, 1.0f},
        { 0.8f, -0.8f, 5.0f, 4.0f, 4.0f, 1.0f},
        {-0.8f, -0.8f, 5.0f, 0.0f, 4.0f, 1.0f}
    };
    fb.rasterize_polygon(0x000a, quad_occluded, 32.0f, ctx, false);
    const auto after_occluded = fb.get_pixel(32, 32);
    check(after_occluded.r == center_far.r && after_occluded.b == center_far.b,
          "Farther polygon at z=5.0 must be rejected by Z-buffer at z=2.0");

    // 3. Texture op 3 (FUN_1002bd20's last argument, modes 3 and 8..11): texels whose bit 15
    // is clear are transparent. Mode 6 passes 0, so it draws them.
    mech2::Image black_tex;
    black_tex.width = 4;
    black_tex.height = 4;
    black_tex.pixels.assign(16, mech2::RgbColor{0, 0, 0});
    black_tex.alpha_clear.assign(16, 1);
    ctx.texture_table.add_frame(2, 1);
    ctx.texture_table.bind(257, 1);
    ctx.cel_images[2] = black_tex;
    std::vector<mech2::RasterVertex3D> quad_near = {
        {-0.8f,  0.8f, 1.0f, 0.0f, 0.0f, 1.0f},
        { 0.8f,  0.8f, 1.0f, 4.0f, 0.0f, 1.0f},
        { 0.8f, -0.8f, 1.0f, 4.0f, 4.0f, 1.0f},
        {-0.8f, -0.8f, 1.0f, 0.0f, 4.0f, 1.0f}
    };
    fb.rasterize_polygon(0xa001, quad_near, 32.0f, ctx, true);
    const auto after_colorkey = fb.get_pixel(32, 32);
    check(after_colorkey.b == center_far.b, "Mode 10 alpha-clear texels must be transparent");
    {
        mech2::SoftwareFramebuffer drawn(64, 64);
        drawn.clear(0, 0, 255);
        drawn.rasterize_polygon(0x6001, quad_near, 32.0f, ctx, true);
        const auto mode6 = drawn.get_pixel(32, 32);
        check(mode6.r == 0 && mode6.g == 0 && mode6.b == 0, "Mode 6 has no texel alpha: clear texels draw");
    }

    // 4. Mode 7 (0x708c): canopy glass with UV rotation
    fb.rasterize_polygon(0x708c, quad_near, 32.0f, ctx, true);
    check(fb.zbuffer()[32 * 64 + 32] < 1.5f, "Mode 7 closer canopy quad updated Z-buffer");
    {
        // FUN_10026b30 draws mode 7 through FUN_1002bd20 like mode 5 (affine, no texel alpha) and
        // FUN_100649e0 sets no blend state: the texel replaces the background. The port once drew
        // every mode 7 face at 210/255, so a Timber Wolf's torso showed the sky behind it.
        mech2::SoftwareFramebuffer drawn(64, 64);
        drawn.clear(255, 0, 0);
        drawn.rasterize_polygon(0x7f00, quad_near, 32.0f, ctx, false);
        const auto mode7 = drawn.get_pixel(32, 32);
        check(mode7.r == 40 && mode7.g == 200 && mode7.b == 240, "Mode 7 is opaque");
    }

    // 5. Mode 15 (0xf000): Solid color from texture average
    fb.clear(0, 0, 0);
    fb.rasterize_polygon(0xf000, quad_near, 32.0f, ctx, true);
    const auto mode15_px = fb.get_pixel(32, 32);
    check(mode15_px.b > 150, "Mode 15 rendered using CEL average color");

    // 6. DAT_101827a8 light color (FUN_1002bd20): night vision (0,255,8) replaces the
    // vertex light, so texel (40,200,240) modulates to (0, 200, 240*8/255 = 7).
    fb.clear(0, 0, 0);
    auto dim = quad_far;
    for (auto& v : dim) v.shade = 0.5f;
    ctx.light_color_enabled = true;
    ctx.light_color = {0, 255, 8};
    fb.rasterize_polygon(0x5000, dim, 32.0f, ctx, true);
    const auto nv_px = fb.get_pixel(32, 32);
    check(nv_px.r == 0 && (nv_px.g == 200 || nv_px.g == 199) && nv_px.b == 7,
          "Night-vision light color tints textured polygons, ignoring vertex light");
    ctx.light_color_enabled = false;
    fb.clear(0, 0, 0);
    fb.rasterize_polygon(0x5000, dim, 32.0f, ctx, true);
    const auto lit_px = fb.get_pixel(32, 32);
    check(lit_px.g >= 99 && lit_px.g <= 100 && lit_px.r >= 19 && lit_px.r <= 20,
          "Without the light color the vertex light (0.5) applies");
}

void test_corpus_timbrwlf(const char* prj_path) {
    const auto project = mech2::Project::load(prj_path);
    const mech2::Entry* timbrwlf = nullptr;
    for (const auto& entry : project.entries()) {
        if (entry.category == "BWD" && entry.filename == "TIMBRWLF.BWD") {
            timbrwlf = &entry;
            break;
        }
    }
    check(timbrwlf != nullptr, "TIMBRWLF.BWD must exist in MW2.PRJ");

    const auto materials = mech2::load_scene_materials(project, timbrwlf);
    // Independently derive FUN_1002c500's average from original RGB555 words,
    // rather than the decoded RGB888 image used by the renderer.
    for (const auto& entry : project.entries()) {
        if (entry.category != "CEL" || !materials.cel_average_colors.contains(entry.id)) continue;
        const auto bytes = project.data(entry);
        const std::size_t count = (bytes.size() - 4) / 2;
        check(count >= 8, "Native average-color divisor requires at least eight texels");
        std::array<std::uint64_t, 3> sum{};
        for (std::size_t i = 0; i < count; ++i) {
            const auto texel = static_cast<unsigned>(bytes[4 + i * 2]) |
                (static_cast<unsigned>(bytes[5 + i * 2]) << 8);
            sum[0] += (texel >> 10) & 31;
            sum[1] += (texel >> 5) & 31;
            sum[2] += texel & 31;
        }
        const auto actual = materials.cel_average_colors.at(entry.id);
        check(actual.r == sum[0] / (count >> 3) && actual.g == sum[1] / (count >> 3) &&
              actual.b == sum[2] / (count >> 3), "Native RGB555 average must match original texel words");
    }
    // Verify Timber Wolf static texture bindings (256, 271, 276, 293, 294, 295, 312, 396) resolve to real CEL images
    for (const int binding : {256, 271, 276, 293, 294, 295, 312, 396}) {
        const auto* img = materials.resolve_binding_image(binding);
        check(img != nullptr, "Timber Wolf texture binding must resolve to decoded CEL image");
        check(img->width > 0 && img->height > 0 && !img->pixels.empty(), "Resolved CEL image must have non-empty pixels");
    }
    check(materials.luma_table.has_value(), "STANDARD.TBL LUMA table must be loaded");

    // Render assembled TIMBRWLF.BWD scene into a 320x240 SoftwareFramebuffer
    const auto scene = mech2::load_scene(project, *timbrwlf, 0);
    mech2::SoftwareFramebuffer fb(320, 240);
    fb.clear(14, 19, 28);

    // Compute scene bounding sphere center & radius over face-referenced vertices
    float min_x = 1e30f, min_y = 1e30f, min_z = 1e30f;
    float max_x = -1e30f, max_y = -1e30f, max_z = -1e30f;
    std::size_t total_faces = 0;
    for (const auto& object : scene.objects) {
        for (const auto& mesh : object.meshes) {
            total_faces += mesh.faces.size();
            for (const auto& face : mesh.faces) {
                if (face.indices.size() < 3) continue;
                for (const auto idx : face.indices) {
                    const auto& raw = mesh.vertices.at(idx);
                    const auto pt = object.world.apply({
                        static_cast<float>(raw.x) * object.scale.x,
                        static_cast<float>(raw.y) * object.scale.y,
                        static_cast<float>(raw.z) * object.scale.z});
                    min_x = std::min(min_x, pt.x); max_x = std::max(max_x, pt.x);
                    min_y = std::min(min_y, pt.y); max_y = std::max(max_y, pt.y);
                    min_z = std::min(min_z, pt.z); max_z = std::max(max_z, pt.z);
                }
            }
        }
    }
    const float cx = 0.5f * (min_x + max_x);
    const float cy = 0.5f * (min_y + max_y);
    const float cz = 0.5f * (min_z + max_z);
    const float dx = max_x - min_x, dy = max_y - min_y, dz = max_z - min_z;
    const float inv_radius = 2.0f / std::max(1.0f, std::sqrt(dx * dx + dy * dy + dz * dz));

    std::size_t polygons_submitted = 0;
    for (const auto& object : scene.objects) {
        for (const auto& mesh : object.meshes) {
            for (const auto& face : mesh.faces) {
                if (face.indices.size() < 3) continue;
                std::vector<mech2::RasterVertex3D> verts;
                verts.reserve(face.indices.size());
                for (const auto idx : face.indices) {
                    const auto& raw = mesh.vertices.at(idx);
                    const auto world_pt = object.world.apply({
                        static_cast<float>(raw.x) * object.scale.x,
                        static_cast<float>(raw.y) * object.scale.y,
                        static_cast<float>(raw.z) * object.scale.z});
                    verts.push_back({
                        .cam_x = (world_pt.x - cx) * inv_radius,
                        .cam_y = (world_pt.y - cy) * inv_radius,
                        .cam_z = (world_pt.z - cz) * inv_radius + 2.5f,
                        .u = static_cast<float>(raw.u),
                        .v = static_cast<float>(raw.v),
                        .shade = 0.85f
                    });
                }
                fb.rasterize_polygon(face.attr, verts, 300.0f, materials, true);
                ++polygons_submitted;
            }
        }
    }

    std::size_t depth_written = 0;
    std::set<std::uint32_t> unique_colors;
    for (std::size_t i = 0; i < fb.zbuffer().size(); ++i) {
        if (std::isfinite(fb.zbuffer()[i])) {
            ++depth_written;
            const std::uint32_t packed =
                (static_cast<std::uint32_t>(fb.rgb()[i * 3 + 0]) << 16) |
                (static_cast<std::uint32_t>(fb.rgb()[i * 3 + 1]) << 8) |
                static_cast<std::uint32_t>(fb.rgb()[i * 3 + 2]);
            unique_colors.insert(packed);
        }
    }

    check(scene.objects.size() == 26, "TIMBRWLF.BWD representation 0 must have 26 objects");
    check(polygons_submitted > 200, "TIMBRWLF.BWD representation 0 must submit > 200 polygons");
    check(depth_written > 2000, "Rasterized TIMBRWLF.BWD must cover > 2000 depth-buffered pixels");
    check(unique_colors.size() > 64, "Textured + shaded TIMBRWLF.BWD must produce > 64 distinct RGB colors");
    std::cout << "Rasterized TIMBRWLF.BWD: " << polygons_submitted << "/" << total_faces << " polygons, "
              << depth_written << " Z-buffered pixels, " << unique_colors.size()
              << " unique textured RGB colors\n";
}

// ATI3DCIF has no Z state (FUN_10063af0 sets none): with the test off a later, deeper
// triangle still covers an earlier, nearer one (FUN_10029da0 painter's order).
void test_painter_order() {
    mech2::SoftwareFramebuffer fb(4, 4);
    fb.clear(0, 0, 0);
    const auto tri = [&](float z, float r) {
        mech2::C3dVertex a{}, b{}, c{};
        a.x = -1; a.y = -1; b.x = 9; b.y = -1; c.x = -1; c.y = 9;
        for (auto* v : {&a, &b, &c}) { v->z = z; v->w = 1.0f / z; v->r = r; }
        fb.rasterize_triangle(a, b, c, nullptr, false);
    };
    tri(1.0f, 200.0f);
    tri(5.0f, 100.0f);
    check(fb.get_pixel(1, 1).r == 200, "the depth test keeps the nearer triangle");
    fb.set_depth_test(false);
    tri(9.0f, 50.0f);
    check(fb.get_pixel(1, 1).r == 50, "without it the last triangle wins");
}

// FUN_1002bd20 under the orthographic LAB_100013a0 projection: the screen points are given,
// but the w = +0x8c / depth path still weights the UVs by the vertex depth (+8).
void test_screen_polygon_depth_weighting() {
    mech2::SceneMaterialContext ctx;
    ctx.texture_filter = false; // Texel identity: point sampling.
    mech2::Image strip;
    strip.width = 8;
    strip.height = 1;
    for (int k = 0; k < 8; ++k) strip.pixels.push_back({static_cast<std::uint8_t>(10 + 30 * k), 50, 50});
    ctx.texture_table.add_frame(1, 0);
    ctx.texture_table.bind(256, 0);
    ctx.cel_images[1] = strip;
    // Quad (0,0)-(16,2), u 0 on the left at depth 1 and 8 on the right at depth 3. Pixel 8's
    // centre is t = 8.5 / 16 across: w = 1 - t * 2/3 = 0.645833, s = t / 3 = 0.177083, so
    // u = s / w = 0.274194 -> texel 2 (r 70). Affine u would be t -> texel 4 (r 130).
    const std::vector<mech2::RasterVertex3D> quad{
        {0, 0, 1.0f, 0.0f, 0.0f, 1.0f}, {0, 0, 3.0f, 8.0f, 0.0f, 1.0f},
        {0, 0, 3.0f, 8.0f, 1.0f, 1.0f}, {0, 0, 1.0f, 0.0f, 1.0f, 1.0f}};
    const std::vector<std::array<float, 2>> screen{{0.0f, 0.0f}, {16.0f, 0.0f}, {16.0f, 2.0f}, {0.0f, 2.0f}};
    mech2::SoftwareFramebuffer fb(32, 8);
    fb.set_depth_test(false);
    fb.clear(0, 0, 0);
    fb.rasterize_screen_polygon(0x5000, quad, screen, ctx, false);
    const auto persp = fb.get_pixel(8, 0);
    check(persp.r >= 69 && persp.r <= 70, "Mode 5 weights UVs by 1/depth under fixed screen points");
    // Modes 6 and 10 set DAT_10182534 = 1 around FUN_1002bd20: w = 1, affine.
    fb.clear(0, 0, 0);
    fb.rasterize_screen_polygon(0x6000, quad, screen, ctx, false);
    const auto affine = fb.get_pixel(8, 0);
    check(affine.r >= 129 && affine.r <= 130, "Mode 6 stays affine (DAT_10182534 forced to 1)");
}

// FUN_1002a530: a mode 3 face is a camera-facing square standing on its (u 0, v 0) and
// (u 0, v != 0) vertices, masked on the texture's alpha-clear texels.
void test_mode3_sprite() {
    mech2::SceneMaterialContext ctx;
    ctx.texture_filter = false;
    mech2::Image tex;
    tex.width = 2;
    tex.height = 2;
    tex.pixels = {{0, 0, 0}, {0, 0, 0}, {20, 200, 20}, {20, 200, 20}};
    tex.alpha_clear = {1, 1, 0, 0}; // The shrubs' clear texels: black with bit 15 clear.
    ctx.texture_table.add_frame(1, 0);
    ctx.texture_table.bind(36, 0);
    ctx.cel_images[1] = tex;
    // A at screen (32, 22), B at (32, 32): the square spans x 27..37, y 22..32.
    const std::vector<mech2::RasterVertex3D> tri{
        {0.0f, 0.0f, 10.0f, 0.0f, 64.0f, 1.0f}, {1.0f, 0.0f, 10.0f, 64.0f, 0.0f, 1.0f},
        {0.0f, 1.0f, 10.0f, 0.0f, 0.0f, 1.0f}};
    mech2::SoftwareFramebuffer fb(64, 64);
    fb.set_depth_test(false);
    fb.clear(90, 0, 0);
    fb.rasterize_polygon(0x3240, tri, 100.0f, ctx, true, 0.1f);
    check(fb.get_pixel(35, 30).g == 200 && fb.get_pixel(29, 30).g == 200, "the sprite's lower half is drawn square");
    check(fb.get_pixel(32, 24).r == 90 && fb.get_pixel(32, 24).g == 0, "alpha-clear texels are see-through");
    check(fb.get_pixel(25, 30).r == 90 && fb.get_pixel(39, 30).r == 90, "nothing outside the square");
}

} // namespace

void test_mode4_vertex_color() {
    // FUN_1003fce0 stores each Gouraud face's record RGB in its vertices and FUN_10027070
    // draws rgb * light, ignoring the face's palette index (the play palette's 0xf0 is black).
    mech2::SceneMaterialContext ctx;
    ctx.palette_floats = mech2::build_palette_float_table(ctx.palette);
    mech2::SoftwareFramebuffer fb(64, 64);
    const auto quad = [](float u, float shade) {
        const mech2::RgbColor strut{77, 94, 107};
        return std::vector<mech2::RasterVertex3D>{
            {-0.8f, 0.8f, 2.0f, u, 0.0f, shade, strut}, {0.8f, 0.8f, 2.0f, u, 0.0f, shade, strut},
            {0.8f, -0.8f, 2.0f, u, 0.0f, shade, strut}, {-0.8f, -0.8f, 2.0f, u, 0.0f, shade, strut}};
    };
    fb.clear(0, 0, 0);
    fb.rasterize_polygon(0x44f0, quad(19712.0f, 0.5f), 32.0f, ctx, true);
    auto c = fb.get_pixel(32, 32);
    check(c.r >= 36 && c.r <= 40 && c.g >= 45 && c.g <= 49 && c.b >= 51 && c.b <= 55,
          "Mode 4 draws the vertex RGB times the light");
    fb.clear(0, 0, 0);
    fb.rasterize_polygon(0x44f0, quad(10.0f, 0.5f), 32.0f, ctx, true);
    c = fb.get_pixel(32, 32);
    check(c.r >= 75 && c.g >= 92 && c.b >= 105, "Mode 4 skips the light when 0 < u < 48");
}

// FUN_1002c150: the world's BMPJ groups keep their frames and periods, every frame is
// decoded, and advancing the table steps an animated binding to another image.
void test_corpus_texture_animation(const char* prj_path) {
    const auto project = mech2::Project::load(prj_path);
    const mech2::Entry* world = nullptr;
    for (const auto& entry : project.entries())
        if (entry.category == "BWD" && entry.filename == "AMY_SCN1.BWD") world = &entry;
    check(world != nullptr, "AMY_SCN1.BWD must exist in MW2.PRJ");
    auto materials = mech2::load_scene_materials(project, world);
    int animated = -1;
    for (int b = 0; b < static_cast<int>(mech2::TextureTable::capacity) && animated < 0; ++b) {
        const auto& binding = materials.texture_table.binding(b);
        if (binding.group < 0 || binding.period == 0 || binding.mode == 0 || binding.state < 0) continue;
        const auto& frames = materials.texture_table.group(binding.group);
        if (frames[0] > 0 && frames[1] > 0 && frames[0] != frames[1]) animated = b;
    }
    check(animated >= 0, "AMY_SCN1 keeps an animated texture binding");
    const auto& frames = materials.texture_table.group(materials.texture_table.binding(animated).group);
    for (const auto frame : frames) {
        if (frame < 1) break;
        check(materials.cel_images.contains(static_cast<std::uint16_t>(frame)), "every animation frame is decoded");
    }
    const auto first = materials.texture_table.image_id(animated);
    const auto period = materials.texture_table.binding(animated).period;
    materials.texture_table.advance(1);
    materials.texture_table.advance(1u + period);
    check(materials.texture_table.image_id(animated) != first, "advancing one period changes the frame");
}

// FUN_1003e680 (DUMP_GIF): "mw2%04d.888", two 16-bit words, then red, green and blue bytes of
// 5 bits shifted left by 3.
void test_image_dump() {
    check(mech2::native_image_dump_name(0) == "mw20000.888" && mech2::native_image_dump_name(999) == "mw20999.888",
          "the dump's name is mw2%04d.888");
    const std::vector<std::uint8_t> rgb{0xff, 0x80, 0x07, 0x08, 0x00, 0xf9};
    const auto dump = mech2::native_image_dump(2, 1, rgb);
    const std::vector<std::uint8_t> expected{2, 0, 1, 0, 0xf8, 0x80, 0x00, 0x08, 0x00, 0xf8};
    check(dump == expected, "two words, then 5-bit channels shifted left by 3");
    check(mech2::native_image_dump(640, 480, std::vector<std::uint8_t>(640 * 480 * 3)).size() == 4 + 640 * 480 * 3,
          "a 640x480 dump is 921604 bytes");
    bool thrown = false;
    try { (void)mech2::native_image_dump(2, 2, rgb); } catch (const std::invalid_argument&) { thrown = true; }
    check(thrown, "a short frame is refused");
    std::cout << "[PASS] FUN_1003e680 image dump\n";
}

int main(int argc, char** argv) {
    try {
        test_c3d_vertex_and_clipper();
        test_uv_rotation_and_mipmap();
        test_software_rasterizer_modes();
        test_painter_order();
        test_screen_polygon_depth_weighting();
        test_mode4_vertex_color();
        test_mode3_sprite();
        test_image_dump();
        if (argc > 1) {
            test_corpus_timbrwlf(argv[1]);
            test_corpus_texture_animation(argv[1]);
        }
        std::cout << "3D software rasterizer and ATI3DCIF pipeline tests passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "rasterizer_test failed: " << e.what() << '\n';
        return 1;
    }
}
