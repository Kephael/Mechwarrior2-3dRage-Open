// The GPU renderer against the software reference. Each scene is drawn three ways:
//   - directly by SoftwareFramebuffer (the reference),
//   - deferred through SoftwareReplayBackend, which must reproduce the reference exactly,
//   - deferred through VulkanRenderer, which must match it exactly: the fragment shader evaluates
//     the software rasteriser's own barycentrics, coverage test, interpolation and correctly
//     rounded divisions. Only alpha blending may differ, by one level: the blend unit rounds
//     where the software truncates.
// Exits 77 (skipped) when no Vulkan device is usable, and also on a device that cannot be
// exact (VulkanRenderer::pixel_exact, MoltenVK for one): there the scenes still run and their
// differences are printed, but none is a failure. MW2_VULKAN_NO_CONSERVATIVE=1 takes that path
// on any device.
#include "mech2/rasterizer.hpp"
#include "mech2/vulkan_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstring>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace mech2;

namespace {

int failures = 0;
bool gpu_exact = true;       // VulkanRenderer::pixel_exact: the GPU comparisons count.
int gpu_differences = 0;     // GPU comparisons that failed on a device that cannot be exact.
const char* stage = "start"; // What was running, for the abort handler.
void check(bool condition, const std::string& message);
// A comparison of the GPU's output with the reference: a failure only on an exact device.
void check_gpu(bool condition, const std::string& message) {
    if (gpu_exact) return check(condition, message);
    if (condition) return;
    ++gpu_differences;
    std::cout << "differs (not exact on this device): " << message << '\n';
}
void check(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

Image pattern(int w, int h, bool masked) {
    Image image;
    image.width = static_cast<std::uint16_t>(w);
    image.height = static_cast<std::uint16_t>(h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const bool check_cell = ((x / 8) + (y / 8)) % 2 == 0;
            image.pixels.push_back({static_cast<std::uint8_t>(x * 255 / std::max(1, w - 1)),
                                    static_cast<std::uint8_t>(check_cell ? 220 : 40),
                                    static_cast<std::uint8_t>(y * 255 / std::max(1, h - 1))});
        }
    if (masked)
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) image.alpha_clear.push_back(((x / 5) % 3 == 0) ? 1 : 0);
    return image;
}

C3dVertex vertex(float x, float y, float depth, float u, float v, float r, float g, float b, float a = 255.0f,
                 bool perspective = true) {
    C3dVertex out;
    out.x = x;
    out.y = y;
    out.z = depth;
    out.w = perspective ? 1.0f / depth : 1.0f;
    out.s = perspective ? u * out.w : u;
    out.t = perspective ? v * out.w : v;
    out.r = r;
    out.g = g;
    out.b = b;
    out.a = a;
    return out;
}

struct Textures {
    Image plain = pattern(64, 64, false);
    Image masked = pattern(32, 32, true);
    Image odd = pattern(37, 23, false);
};

using Scene = std::function<void(SoftwareFramebuffer&, const Textures&)>;

struct Comparison {
    std::size_t differing{}, total{};
    int max_difference{};
};

Comparison compare(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b) {
    Comparison result;
    result.total = a.size() / 3;
    for (std::size_t i = 0; i < result.total; ++i) {
        int worst = 0;
        for (int c = 0; c < 3; ++c) worst = std::max(worst, std::abs(int(a[i * 3 + c]) - int(b[i * 3 + c])));
        if (worst > 1) ++result.differing;
        result.max_difference = std::max(result.max_difference, worst);
    }
    return result;
}

// Draws a scene directly, through the replay backend and through Vulkan, then compares.
void run(const char* name, int width, int height, const Scene& scene, const Textures& textures, VulkanRenderer& gpu,
         int allowed_difference = 0) {
    stage = name;
    SoftwareFramebuffer reference(width, height);
    scene(reference, textures);

    SoftwareReplayBackend replay;
    replay.begin_frame(width, height);
    SoftwareFramebuffer replayed(width, height);
    replayed.begin_deferred(&replay);
    scene(replayed, textures);
    replayed.end_deferred();
    check(replay.frame().rgb() == reference.rgb(), std::string(name) + ": replay differs from the reference");

    gpu.begin_frame(width, height);
    SoftwareFramebuffer deferred(width, height);
    deferred.begin_deferred(&gpu);
    scene(deferred, textures);
    deferred.end_deferred();
    std::vector<std::uint8_t> gpu_rgb(static_cast<std::size_t>(width) * height * 3);
    gpu.finish(gpu_rgb);
    if (const char* dump = std::getenv("MW2_RENDER_TEST_DUMP")) { // Optional: the two frames as PPMs.
        for (const auto& [suffix, pixels] : {std::pair<const char*, const std::vector<std::uint8_t>*>{"reference", &reference.rgb()},
                                             {"gpu", &gpu_rgb}}) {
            std::string path = std::string(dump) + "/" + name + "-" + suffix + ".ppm";
            std::replace(path.begin() + static_cast<std::ptrdiff_t>(std::string(dump).size()) + 1, path.end(), ' ', '_');
            if (FILE* out = std::fopen(path.c_str(), "wb")) {
                std::fprintf(out, "P6\n%d %d\n255\n", width, height);
                std::fwrite(pixels->data(), 1, pixels->size(), out);
                std::fclose(out);
            }
        }
    }
    const auto result = compare(reference.rgb(), gpu_rgb);
    std::printf("%-28s largest difference from the reference %d (allowed %d), %zu of %zu pixels differ by more than 1\n",
                name, result.max_difference, allowed_difference, result.differing, result.total);
    std::fflush(stdout);
    check_gpu(result.max_difference <= allowed_difference, std::string(name) + ": the GPU frame differs from the reference");
}

void test_drm_card_has_screen() {
    const auto card = std::filesystem::temp_directory_path() / ("mech2-drm-card-test-" + std::to_string(std::rand()));
    const auto connector = [&](const char* name, const char* status) {
        std::filesystem::create_directories(card / name);
        std::ofstream(card / name / "status") << status << '\n';
    };
    check(!drm_card_has_screen(card), "a missing card has no screen");
    std::filesystem::create_directories(card / "power");
    std::ofstream(card / "dev") << "226:2\n";
    check(!drm_card_has_screen(card), "a card without connectors has no screen");
    connector("card2-DP-5", "disconnected");
    connector("card2-DP-6", "unknown");
    check(!drm_card_has_screen(card), "only a connected connector counts");
    connector("card2-DP-4", "connected");
    check(drm_card_has_screen(card), "a connected connector is a screen");
    std::filesystem::remove_all(card);
}

} // namespace

int main() {
    // A driver that aborts takes buffered output with it: write as it happens, and say where.
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    // Only async-signal-safe calls in the handler: stdio could be holding its lock when the
    // driver aborts.
    std::signal(SIGABRT, [](int) {
        const auto say = [](const char* text) {
#ifdef _WIN32
            (void)_write(2, text, static_cast<unsigned>(std::strlen(text)));
#else
            (void)!write(2, text, std::strlen(text));
#endif
        };
        say("aborted during: ");
        say(stage);
        say("\n");
        std::_Exit(134);
    });
    stage = "the DRM connector test";
    test_drm_card_has_screen();
    stage = "creating the renderer";
    std::unique_ptr<VulkanRenderer> gpu;
    try {
        gpu = std::make_unique<VulkanRenderer>();
    } catch (const std::exception& error) {
        std::cout << "skipped: " << error.what() << '\n';
        return failures ? 1 : 77;
    }
    std::cout << "GPU: " << gpu->device_name() << '\n';
    gpu_exact = gpu->pixel_exact();
    if (!gpu_exact) std::cout << "this device has no conservative rasterisation: its frames are compared but cannot be exact\n";
    const Textures textures;
    constexpr int W = 320, H = 240;

    run("gouraud, painter's order", W, H, [](SoftwareFramebuffer& fb, const Textures&) {
        fb.clear(10, 20, 30);
        fb.set_depth_test(false);
        fb.rasterize_triangle(vertex(10, 10, 5, 0, 0, 255, 0, 0, 255, false), vertex(300, 30, 5, 0, 0, 0, 255, 0, 255, false),
                              vertex(150, 220, 5, 0, 0, 0, 0, 255, 255, false));
        fb.rasterize_triangle(vertex(40, 200, 9, 0, 0, 250, 250, 250, 255, false), vertex(280, 180, 9, 0, 0, 30, 30, 30, 255, false),
                              vertex(200, 20, 9, 0, 0, 128, 64, 200, 255, false));
    }, textures, *gpu);

    run("perspective nearest", W, H, [](SoftwareFramebuffer& fb, const Textures& t) {
        fb.clear(0, 0, 0);
        fb.set_depth_test(false);
        const auto a = vertex(20, 220, 2, 0, 1.5f, 255, 255, 255), b = vertex(300, 220, 2, 2, 1.5f, 255, 255, 255);
        const auto c = vertex(240, 40, 12, 2, 0, 180, 200, 255), d = vertex(80, 40, 12, 0, 0, 255, 180, 120);
        fb.rasterize_triangle(a, b, c, &t.plain);
        fb.rasterize_triangle(a, c, d, &t.plain);
    }, textures, *gpu);

    run("perspective bilinear", W, H, [](SoftwareFramebuffer& fb, const Textures& t) {
        fb.clear(0, 0, 0);
        fb.set_depth_test(false);
        const auto a = vertex(20, 220, 2, -0.3f, 2.2f, 255, 255, 255), b = vertex(300, 220, 2, 3.1f, 2.2f, 255, 255, 255);
        const auto c = vertex(240, 40, 12, 3.1f, -0.4f, 200, 220, 255), d = vertex(80, 40, 12, -0.3f, -0.4f, 255, 200, 160);
        fb.rasterize_triangle(a, b, c, &t.odd, true, true);
        fb.rasterize_triangle(a, c, d, &t.odd, true, true);
    }, textures, *gpu);

    run("affine bilinear", W, H, [](SoftwareFramebuffer& fb, const Textures& t) {
        fb.clear(0, 0, 0);
        fb.set_depth_test(false);
        fb.rasterize_triangle(vertex(10, 10, 4, -0.3f, -0.4f, 255, 255, 255, 255, false),
                              vertex(310, 20, 4, 3.1f, -0.4f, 200, 220, 255, 255, false),
                              vertex(160, 230, 4, 1.2f, 2.2f, 255, 200, 160, 255, false), &t.odd, false, true);
    }, textures, *gpu);

    run("affine textures", W, H, [](SoftwareFramebuffer& fb, const Textures& t) {
        fb.clear(0, 0, 0);
        fb.set_depth_test(false);
        fb.rasterize_triangle(vertex(10, 10, 4, 0, 0, 255, 255, 255, 255, false),
                              vertex(310, 20, 4, 2.5f, 0, 255, 128, 255, 255, false),
                              vertex(160, 230, 4, 1.2f, 3, 128, 255, 255, 255, false), &t.plain, false, false);
    }, textures, *gpu);

    run("masked texels", W, H, [](SoftwareFramebuffer& fb, const Textures& t) {
        fb.clear(70, 0, 70);
        fb.set_depth_test(false);
        fb.rasterize_triangle(vertex(10, 10, 3, 0, 0, 255, 255, 255), vertex(310, 10, 3, 4, 0, 255, 255, 255),
                              vertex(160, 120, 3, 2, 2, 255, 255, 255), &t.masked, true, false, true);
        fb.rasterize_triangle(vertex(10, 120, 3, 0, 0, 255, 255, 255), vertex(310, 120, 3, 4, 0, 255, 255, 255),
                              vertex(160, 230, 3, 2, 2, 255, 255, 255), &t.masked, true, true, true);
    }, textures, *gpu);

    run("alpha blending", W, H, [](SoftwareFramebuffer& fb, const Textures& t) {
        fb.clear(200, 100, 50);
        fb.set_depth_test(false);
        fb.rasterize_triangle(vertex(10, 10, 3, 0, 0, 255, 255, 255, 30), vertex(310, 10, 3, 3, 0, 255, 255, 255, 200),
                              vertex(160, 230, 3, 1, 3, 255, 255, 255, 120), &t.plain, true, false, false, true);
        fb.rasterize_triangle(vertex(0, 230, 2, 0, 0, 0, 255, 0, 128), vertex(320, 230, 2, 0, 0, 0, 0, 255, 128),
                              vertex(160, 60, 2, 0, 0, 255, 0, 0, 128), nullptr, true, false, false, true);
    }, textures, *gpu, 1);

    run("depth test and decal bias", W, H, [](SoftwareFramebuffer& fb, const Textures& t) {
        fb.clear(0, 0, 0);
        fb.set_depth_test(true);
        // Near first, then a far triangle behind it, then a coplanar decal on the near one.
        fb.rasterize_triangle(vertex(20, 20, 3, 0, 0, 250, 0, 0), vertex(300, 40, 3, 0, 0, 250, 0, 0),
                              vertex(100, 220, 3, 0, 0, 250, 0, 0));
        fb.rasterize_triangle(vertex(0, 0, 8, 0, 0, 0, 250, 0), vertex(320, 0, 8, 0, 0, 0, 250, 0),
                              vertex(160, 240, 8, 0, 0, 0, 250, 0));
        fb.rasterize_triangle(vertex(60, 60, 3, 0, 0, 255, 255, 255), vertex(220, 70, 3, 2, 0, 255, 255, 255),
                              vertex(110, 180, 3, 1, 2, 255, 255, 255), &t.plain, true, false, false, false, true);
        fb.set_depth_test(false);
    }, textures, *gpu);

    run("layers and depth clears", W, H, [](SoftwareFramebuffer& fb, const Textures& t) {
        fb.clear(30, 60, 90);
        for (int y = 120; y < 240; ++y)
            for (int x = 0; x < 320; ++x) fb.set_pixel(x, y, 60, 50, 20); // The ground fill.
        fb.set_depth_test(true);
        fb.rasterize_triangle(vertex(20, 200, 4, 0, 0, 255, 255, 255), vertex(300, 200, 4, 2, 0, 255, 255, 255),
                              vertex(160, 30, 4, 1, 2, 255, 255, 255), &t.plain);
        fb.draw_line(0, 0, 319, 239, 255, 255, 0); // Between batches.
        fb.clear_depth();
        fb.rasterize_triangle(vertex(0, 100, 9, 0, 0, 0, 200, 200), vertex(320, 100, 9, 0, 0, 0, 200, 200),
                              vertex(160, 239, 9, 0, 0, 0, 200, 200)); // Passes: depth was cleared.
        for (int y = 5; y < 40; ++y)
            for (int x = 250; x < 315; ++x)
                if ((x + y) % 3) fb.set_pixel(x, y, 255, 255, 255); // A sparse HUD overlay.
    }, textures, *gpu);

    run("read-back mid-frame", W, H, [](SoftwareFramebuffer& fb, const Textures& t) {
        fb.clear(0, 0, 40);
        fb.set_depth_test(true);
        fb.rasterize_triangle(vertex(10, 10, 5, 0, 0, 255, 255, 255), vertex(310, 30, 5, 3, 0, 255, 255, 255),
                              vertex(150, 230, 5, 1, 3, 255, 255, 255), &t.plain);
        // A pane that copies what is under it, darkens it and draws over it (the map's pattern);
        // this read needs the GPU's pixels.
        for (int y = 50; y < 150; ++y)
            for (int x = 100; x < 220; ++x) {
                const auto c = fb.get_pixel(x, y);
                fb.set_pixel(x, y, c.r / 2, c.g / 2, c.b / 2);
            }
        fb.rasterize_triangle(vertex(120, 60, 2, 0, 0, 0, 255, 0), vertex(200, 60, 2, 0, 0, 0, 255, 0),
                              vertex(160, 140, 2, 0, 0, 0, 255, 0)); // Now drawn in software.
        check(fb.zbuffer()[static_cast<std::size_t>(100) * 320 + 160] < 6.0f, "the read-back depth holds the triangle");
    }, textures, *gpu);

    // Frames of small textured cells, each in one draw. Their vertices pass the vertex buffer
    // (64 KiB at first, 455 triangles), so it grows at submission, three times over, and the
    // fragment shader's storage-buffer descriptor has to follow it: a new buffer can come back
    // with the old handle value, so comparing handles misses the change and the shader reads
    // freed memory (VK_ERROR_DEVICE_LOST once a texture slot comes from it). Neighbouring cells
    // use different textures, so a subgroup indexes the texture array with several slots at
    // once (non-uniform indexing).
    for (const int cell : {8, 4, 2}) {
        const std::string name = "textured cells " + std::to_string(cell) + "px";
        run(name.c_str(), W, H, [cell](SoftwareFramebuffer& fb, const Textures& t) {
            fb.clear(0, 0, 0);
            fb.set_depth_test(false);
            const Image* const images[] = {&t.plain, &t.masked, &t.odd};
            for (int cy = 0; cy < H / cell; ++cy)
                for (int cx = 0; cx < W / cell; ++cx) {
                    const int k = (cx + cy) % 3;
                    const float x0 = static_cast<float>(cx * cell), y0 = static_cast<float>(cy * cell);
                    const float x1 = x0 + static_cast<float>(cell), y1 = y0 + static_cast<float>(cell);
                    const float u0 = static_cast<float>(cx) * 0.37f, v0 = static_cast<float>(cy) * 0.29f;
                    const float u1 = u0 + 0.6f, v1 = v0 + 0.45f, depth = 2.0f + static_cast<float>(cx % 5);
                    const auto a = vertex(x0, y0, depth, u0, v0, 255, 255, 255);
                    const auto b = vertex(x1, y0, depth, u1, v0, 230, 255, 200);
                    const auto c = vertex(x1, y1, depth, u1, v1, 255, 210, 255);
                    const auto d = vertex(x0, y1, depth, u0, v1, 200, 230, 255);
                    const bool bilinear = (cx / 2 + cy) % 2 == 0;
                    fb.rasterize_triangle(a, b, c, images[k], true, bilinear, k == 1);
                    fb.rasterize_triangle(a, c, d, images[k], true, bilinear, k == 1);
                }
        }, textures, *gpu);
    }

    // Depth read back: a perspective triangle's stored depths against the software z-buffer.
    {
        auto draw = [&](SoftwareFramebuffer& fb) {
            fb.clear(0, 0, 0);
            fb.set_depth_test(true);
            fb.rasterize_triangle(vertex(10, 10, 2, 0, 0, 255, 255, 255), vertex(310, 30, 7, 0, 0, 255, 255, 255),
                                  vertex(150, 230, 13, 0, 0, 255, 255, 255));
        };
        SoftwareFramebuffer reference(W, H);
        draw(reference);
        gpu->begin_frame(W, H);
        SoftwareFramebuffer deferred(W, H);
        deferred.begin_deferred(gpu.get());
        draw(deferred);
        const auto& depth = deferred.zbuffer(); // Reads the GPU depth back.
        std::size_t compared = 0, exact = 0, infinite_match = 0;
        for (std::size_t i = 0; i < depth.size(); ++i) {
            const float a = reference.zbuffer()[i], b = depth[i];
            if (std::isinf(a) || std::isinf(b)) {
                infinite_match += std::isinf(a) == std::isinf(b);
                continue;
            }
            ++compared;
            exact += a == b;
        }
        deferred.end_deferred();
        std::printf("depth read-back: %zu of %zu covered depths identical to the software z-buffer\n", exact, compared);
        check_gpu(compared > 10000 && exact == compared, "GPU depths equal the software z-buffer");
        check_gpu(infinite_match + compared == depth.size(), "cleared depth reads back as infinity, the same pixels");
    }

    const auto& stats = gpu->stats();
    std::printf("stats: %llu triangles, %llu draws, %llu layers, %llu depth clears, %llu read-backs, %llu submissions, %llu textures\n",
                static_cast<unsigned long long>(stats.triangles), static_cast<unsigned long long>(stats.draws),
                static_cast<unsigned long long>(stats.layers), static_cast<unsigned long long>(stats.depth_clears),
                static_cast<unsigned long long>(stats.read_backs), static_cast<unsigned long long>(stats.submissions),
                static_cast<unsigned long long>(stats.textures));
    check(stats.read_backs >= 2, "the mid-frame read-back reached the GPU");
    stage = "the end";
    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    if (!gpu_exact) {
        std::cout << "skipped: " << gpu_differences << " comparison(s) differ on a device that cannot be exact\n";
        return 77;
    }
    std::cout << "vulkan renderer test passed\n";
    return 0;
}
