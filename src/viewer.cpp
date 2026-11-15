#include "mech2/chassis.hpp"
#include "mech2/cockpit.hpp"
#include "mech2/viewer.hpp"
#include "mech2/fluid_synth.hpp"
#include "mech2/shell_ui.hpp"
#include "mech2/assets.hpp"
#include "mech2/hud2d.hpp"
#include "mech2/rasterizer.hpp"
#include "mech2/scene.hpp"
#include "mech2/sim.hpp"
#include "mech2/native_net.hpp"
#include "mech2/native_input.hpp"
#include "mech2/port_menu.hpp"

#ifdef MECH2_HAS_VULKAN
#include "mech2/vulkan_renderer.hpp"
#include <vulkan/vulkan.h>
#endif
#include <SDL.h>
#ifdef MECH2_HAS_VULKAN
#include <SDL_vulkan.h>
#endif
#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iterator>
#include <array>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <sstream>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace mech2 {
namespace {
using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)>;
using Renderer = std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)>;
using Window = std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)>;

[[noreturn]] void sdl_error(const char* operation) {
    throw std::runtime_error(std::string(operation) + ": " + SDL_GetError());
}
// The play window: resizable, or a borderless desktop-sized one; pixels at the display's own
// density either way, so a scaled desktop does not shrink the frame.
Uint32 play_window_flags(const ViewerOptions& options) {
    return SDL_WINDOW_ALLOW_HIGHDPI | (options.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : SDL_WINDOW_RESIZABLE);
}

// The largest rectangle of the frame's aspect centred in the renderer's output.
SDL_Rect fitted_rect(SDL_Renderer* renderer, int width, int height) {
    int out_w = width, out_h = height;
    SDL_GetRendererOutputSize(renderer, &out_w, &out_h);
    if (width <= 0 || height <= 0 || out_w <= 0 || out_h <= 0) return {0, 0, out_w, out_h};
    const double scale = std::min(static_cast<double>(out_w) / width, static_cast<double>(out_h) / height);
    const int w = static_cast<int>(std::lround(width * scale)), h = static_cast<int>(std::lround(height * scale));
    return {(out_w - w) / 2, (out_h - h) / 2, w, h};
}

void sdl_check(int status, const char* operation) {
    if (status != 0) sdl_error(operation);
}
std::string uppercase(std::string value) {
    for (auto& c : value) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return value;
}
struct Vec3 { double x{}, y{}, z{}; };
struct DisplayVertex {
    Vec3 pos{};
    Vec3 normal{};
    double u{0.0}, v{0.0};
    DisplayVertex() = default;
    DisplayVertex(Vec3 p, Vec3 n, double u_val, double v_val)
        : pos(p), normal(n), u(u_val), v(v_val) {}
};
struct DisplayMesh {
    std::vector<DisplayVertex> vertices;
    std::vector<Face> faces;
};
struct Geometry {
    std::vector<DisplayMesh> meshes;
    Vec3 center;
    double radius{1};
    std::size_t vertices{}, faces{};
};

void fit_geometry(Geometry& result) {
    result.vertices = 0;
    result.faces = 0;
    Vec3 low{std::numeric_limits<double>::max(), std::numeric_limits<double>::max(),
             std::numeric_limits<double>::max()};
    Vec3 high{-low.x, -low.y, -low.z};
    std::size_t visible_vertices{};
    for (const auto& mesh : result.meshes) {
        result.vertices += mesh.vertices.size();
        result.faces += mesh.faces.size();
        std::vector<bool> visible(mesh.vertices.size(), mesh.faces.empty());
        for (const auto& face : mesh.faces) {
            for (const auto index : face.indices) {
                if (index >= visible.size()) throw std::runtime_error("Mesh face references an absent vertex");
                if (face.indices.size() >= 2) visible[index] = true;
            }
        }
        for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
            const auto& v = mesh.vertices[i].pos;
            if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z))
                throw std::runtime_error("Geometry contains a nonfinite vertex");
            if (!visible[i]) continue;
            ++visible_vertices;
            low.x = std::min(low.x, v.x); high.x = std::max(high.x, v.x);
            low.y = std::min(low.y, v.y); high.y = std::max(high.y, v.y);
            low.z = std::min(low.z, v.z); high.z = std::max(high.z, v.z);
        }
    }
    if (!visible_vertices) throw std::runtime_error("Resource contains no drawable vertices");
    result.center = {(high.x + low.x) / 2.0, (high.y + low.y) / 2.0, (high.z + low.z) / 2.0};
    const double dx = high.x - low.x, dy = high.y - low.y, dz = high.z - low.z;
    result.radius = std::max(1.0e-12, std::sqrt(dx * dx + dy * dy + dz * dz) / 2.0);
}

Geometry geometry(const Project& project, const Entry& entry) {
    Geometry result;
    for (auto& mesh : parse_wtb(project.data(entry))) {
        DisplayMesh display;
        display.vertices.reserve(mesh.vertices.size());
        for (const auto& vertex : mesh.vertices) {
            display.vertices.emplace_back(
                Vec3{static_cast<double>(vertex.x), static_cast<double>(vertex.y), static_cast<double>(vertex.z)},
                Vec3{vertex.normal_x, vertex.normal_y, vertex.normal_z},
                static_cast<double>(vertex.u),
                static_cast<double>(vertex.v));
        }
        display.faces = std::move(mesh.faces);
        result.meshes.push_back(std::move(display));
    }
    fit_geometry(result);
    return result;
}

struct Camera {
    double yaw{2.55}, pitch{-0.20}, distance{2.7};
    void reset() { *this = Camera{}; }
};

struct ProjectedPoint {
    float sx{}, sy{};
    float cam_x{}, cam_y{}, cam_z{};
    float u{}, v{};
    float shade{1.0f};
};

void draw(SDL_Renderer* renderer, const Geometry& model, const Camera& camera,
          const SceneMaterialContext& materials, int width, int height,
          int render_mode, bool lighting, const HudOverlayState* hud_state = nullptr) {
    const double cy = std::cos(camera.yaw), sy = std::sin(camera.yaw);
    const double cp = std::cos(camera.pitch), sp = std::sin(camera.pitch);
    const float focal = static_cast<float>(std::min(width, height) * 1.35);
    constexpr std::array<std::array<Uint8, 3>, 6> wire_colors{{
        {87, 215, 225}, {243, 187, 89}, {147, 182, 249},
        {198, 148, 235}, {132, 219, 157}, {240, 139, 143}}};

    // Directional sun vector in camera space (from upper-right-front)
    constexpr Vec3 light_dir = {0.408248, 0.707107, -0.577350};

    SoftwareFramebuffer fb(width, height);
    fb.clear(14, 19, 28);
    // Viewport center guides
    fb.draw_line(0.0f, static_cast<float>(height / 2), static_cast<float>(width - 1), static_cast<float>(height / 2), 28, 38, 51);
    fb.draw_line(static_cast<float>(width / 2), 0.0f, static_cast<float>(width / 2), static_cast<float>(height - 1), 28, 38, 51);

    struct DeferredPoly {
        std::uint16_t attr{};
        std::vector<RasterVertex3D> verts;
    };
    std::vector<DeferredPoly> translucent_polys;
    std::size_t mesh_number = 0;

    for (const auto& mesh : model.meshes) {
        std::vector<ProjectedPoint> projected;
        projected.reserve(mesh.vertices.size());
        for (const auto& v : mesh.vertices) {
            const double x = (v.pos.x - model.center.x) / model.radius;
            const double y = (v.pos.y - model.center.y) / model.radius;
            const double z = (v.pos.z - model.center.z) / model.radius;
            const double rx = cy * x + sy * z, rz = -sy * x + cy * z;
            const double ry = cp * y - sp * rz, depth = sp * y + cp * rz + camera.distance;
            const double safe_depth = std::max(0.05, depth);

            // Camera-space normal rotation & negated dot product (FUN_1003fce0)
            const double nx = cy * v.normal.x + sy * v.normal.z;
            const double nz = -sy * v.normal.x + cy * v.normal.z;
            const double ny = cp * v.normal.y - sp * nz;
            const double eye_nz = sp * v.normal.y + cp * nz;
            const double dot = std::abs(nx * light_dir.x + ny * light_dir.y + eye_nz * light_dir.z);
            const double diffuse = std::clamp(dot, 0.0, 1.0);
            const float shade = lighting ? static_cast<float>(0.45 + 0.55 * diffuse) : 1.0f;

            projected.push_back({
                .sx = static_cast<float>(width / 2.0 + focal * rx / safe_depth),
                .sy = static_cast<float>(height / 2.0 - focal * ry / safe_depth),
                .cam_x = static_cast<float>(rx),
                .cam_y = static_cast<float>(ry),
                .cam_z = static_cast<float>(depth),
                .u = static_cast<float>(v.u),
                .v = static_cast<float>(v.v),
                .shade = shade
            });
        }

        if (render_mode != 0) {
            std::vector<RasterVertex3D> poly_verts;
            for (const auto& face : mesh.faces) {
                if (face.indices.size() < 3) continue;
                for (const auto idx : face.indices) {
                    if (idx >= projected.size())
                        throw std::runtime_error("Mesh face references absent vertex");
                }

                const bool is_glass = (face.render_mode() == 7);
                poly_verts.clear();
                poly_verts.reserve(face.indices.size());
                for (const auto idx : face.indices) {
                    const auto& pt = projected[idx];
                    poly_verts.push_back({
                        .cam_x = pt.cam_x,
                        .cam_y = pt.cam_y,
                        .cam_z = pt.cam_z,
                        .u = pt.u,
                        .v = pt.v,
                        .shade = pt.shade
                    });
                }

                if (is_glass) {
                    translucent_polys.push_back({face.attr, poly_verts});
                } else {
                    fb.rasterize_polygon(face.attr, poly_verts, focal, materials, lighting);
                }

                if (render_mode == 2) {
                    for (std::size_t k = 0; k < face.indices.size(); ++k) {
                        const auto& a = projected[face.indices[k]];
                        const auto& b = projected[face.indices[(k + 1) % face.indices.size()]];
                        if (a.cam_z > 0.05f && b.cam_z > 0.05f) {
                            fb.draw_line(a.sx, a.sy, b.sx, b.sy, 30, 42, 54);
                        }
                    }
                }
            }
        } else {
            // Pure wireframe mode (render_mode == 0)
            const auto& color = wire_colors[mesh_number % wire_colors.size()];
            for (const auto& face : mesh.faces) {
                if (face.indices.size() < 2) continue;
                for (std::size_t i = 0; i < face.indices.size(); ++i) {
                    const auto a = face.indices[i], b = face.indices[(i + 1) % face.indices.size()];
                    if (a >= projected.size() || b >= projected.size())
                        throw std::runtime_error("Mesh face references absent vertex");
                    if (projected[a].cam_z > 0.05f && projected[b].cam_z > 0.05f) {
                        fb.draw_line(projected[a].sx, projected[a].sy,
                                     projected[b].sx, projected[b].sy,
                                     color[0], color[1], color[2]);
                    }
                }
            }
            if (mesh.faces.empty()) {
                for (const auto& p : projected) {
                    if (p.cam_z > 0.05f) {
                        fb.set_pixel(static_cast<int>(std::lround(p.sx)),
                                     static_cast<int>(std::lround(p.sy)),
                                     color[0], color[1], color[2]);
                    }
                }
            }
        }
        ++mesh_number;
    }

    // Second pass: Mode 7 translucent canopy glass & energy beams
    for (const auto& poly : translucent_polys) {
        fb.rasterize_polygon(poly.attr, poly.verts, focal, materials, lighting);
    }

    // Optional 2D HUD overlay composited directly into SoftwareFramebuffer RGB24 buffer
    if (hud_state) {
        render_hud_overlay(fb.rgb(), width, height, *hud_state);
    }

    SDL_Texture* tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STATIC, width, height);
    if (!tex) sdl_error("Create framebuffer texture");
    SDL_UpdateTexture(tex, nullptr, fb.rgb().data(), width * 3);
    SDL_RenderCopy(renderer, tex, nullptr, nullptr);
    SDL_DestroyTexture(tex);
    SDL_RenderPresent(renderer);
}

HudOverlayState make_inspector_hud_state(
    const Camera& camera,
    const std::string& resource_name,
    const VfxFont* font) {
    HudOverlayState hud;
    hud.speed_kph = 64.8f;
    hud.throttle_pct = 75.0f;
    hud.heat = 8.5f;
    hud.max_heat = 30.0f;
    hud.jump_jet_fuel_pct = 100.0f;
    float heading = static_cast<float>(camera.yaw * 180.0 / 3.14159265358979323846);
    while (heading < 0.0f) heading += 360.0f;
    while (heading >= 360.0f) heading -= 360.0f;
    hud.heading_deg = heading;
    hud.torso_twist_deg = 0.0f;
    hud.torso_pitch_deg = static_cast<float>(camera.pitch * 180.0 / 3.14159265358979323846);
    hud.nav_name = "NAV ALPHA";
    hud.nav_distance_m = static_cast<float>(camera.distance * 100.0);
    hud.mission_status = "INSPECT: " + resource_name;
    hud.weapons = {
        {"ER L LASER", 1, -1, 0.0f, true, true},
        {"LRM 20", 2, 24, 0.0f, true, false},
        {"ER M LASER", 1, -1, 0.0f, true, false},
        {"M GUN", 3, 200, 0.0f, true, false}
    };
    hud.font = font;
    return hud;
}

std::optional<VfxFont> load_default_font(const Project& project) {
    for (const auto& entry : project.entries()) {
        if (uppercase(entry.filename) == "BASE6X7.FNT") {
            try {
                return parse_vfx_font(project.data(entry), entry.filename);
            } catch (...) {
                return std::nullopt;
            }
        }
    }
    return std::nullopt;
}

struct View {
    Geometry model;
     std::string name;
};
using Navigate = std::function<std::optional<View>(int)>;

int display_view(View view, const ViewerOptions& options, const SceneMaterialContext& materials,
                 const std::optional<VfxFont>& font, const Navigate& navigate = {}) {
    if (options.width < 64 || options.height < 64 || options.width > 8192 || options.height > 8192)
        throw std::runtime_error("Viewer dimensions must be between 64 and 8192");
    auto& model = view.model;
    Camera camera;
    int current_render_mode = options.render_mode;
    bool lighting = true;
    bool show_hud = options.show_hud;
    const VfxFont* font_ptr = font ? &(*font) : nullptr;

    auto mode_str = [&]() {
        if (current_render_mode == 0) return "wireframe";
        if (current_render_mode == 1) return "textured+shaded";
        return "textured+wire";
    };

    auto report = [&] {
        return std::string("Mech2 rasterizer | ") + view.name + " | " +
            std::to_string(model.vertices) + " vertices, " + std::to_string(model.faces) +
            " faces, " + std::to_string(materials.cel_images.size()) + " CEL textures | mode: " +
            mode_str() + " (1:shaded, 2:shaded+wire, 3:wire) | " +
            "L: light " + (lighting ? "on" : "off") + " | H: hud " + (show_hud ? "on" : "off") +
            " | drag: orbit, wheel: zoom, " +
            (navigate ? "arrows: prev/next, " : "") + "R: reset, Esc: quit";
    };
    std::cout << report() << '\n';

    if (options.screenshot) {
        Surface surface(SDL_CreateRGBSurfaceWithFormat(0, options.width, options.height, 32, SDL_PIXELFORMAT_ARGB8888), SDL_FreeSurface);
        if (!surface) sdl_error("Create screenshot surface");
        Renderer renderer(SDL_CreateSoftwareRenderer(surface.get()), SDL_DestroyRenderer);
        if (!renderer) sdl_error("Create screenshot renderer");
        std::optional<HudOverlayState> hud;
        if (show_hud) hud = make_inspector_hud_state(camera, view.name, font_ptr);
        draw(renderer.get(), model, camera, materials, options.width, options.height,
             current_render_mode, lighting, hud ? &(*hud) : nullptr);
        if (SDL_SaveBMP(surface.get(), options.screenshot->string().c_str()) != 0) sdl_error("Save screenshot");
        return 0;
    }

    if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) sdl_error("Initialize SDL video");
    struct VideoCleanup { ~VideoCleanup() { SDL_QuitSubSystem(SDL_INIT_VIDEO); } } video_cleanup;
    Window window(SDL_CreateWindow(report().c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                  options.width, options.height, SDL_WINDOW_RESIZABLE), SDL_DestroyWindow);
    if (!window) sdl_error("Create viewer window");
    Renderer renderer(SDL_CreateRenderer(window.get(), -1, SDL_RENDERER_SOFTWARE), SDL_DestroyRenderer);
    if (!renderer) sdl_error("Create viewer renderer");

    bool running = true, dirty = true;
    while (running) {
        if (dirty) {
            int width{}, height{};
            sdl_check(SDL_GetRendererOutputSize(renderer.get(), &width, &height), "Read viewer size");
            std::optional<HudOverlayState> hud;
            if (show_hud) hud = make_inspector_hud_state(camera, view.name, font_ptr);
            draw(renderer.get(), model, camera, materials, width, height,
                 current_render_mode, lighting, hud ? &(*hud) : nullptr);
            dirty = false;
        }
        SDL_Event event;
        if (!SDL_WaitEvent(&event)) sdl_error("Wait for viewer event");
        do {
            if (event.type == SDL_QUIT) running = false;
            if (event.type == SDL_WINDOWEVENT) dirty = true;
            if (event.type == SDL_MOUSEMOTION && (event.motion.state & SDL_BUTTON_LMASK)) {
                camera.yaw += event.motion.xrel * 0.008;
                camera.pitch = std::clamp(camera.pitch + event.motion.yrel * 0.008, -1.5, 1.5);
                dirty = true;
            }
            if (event.type == SDL_MOUSEWHEEL) {
                const auto wheel = std::clamp(event.wheel.y, -20, 20);
                camera.distance = std::clamp(camera.distance * std::pow(0.9, wheel), 1.4, 20.0);
                dirty = true;
            }
            if (event.type == SDL_KEYDOWN) {
                const auto key = event.key.keysym.sym;
                if (key == SDLK_ESCAPE) running = false;
                if (key == SDLK_r) { camera.reset(); dirty = true; }
                if (key == SDLK_1) { current_render_mode = 1; SDL_SetWindowTitle(window.get(), report().c_str()); dirty = true; }
                if (key == SDLK_2) { current_render_mode = 2; SDL_SetWindowTitle(window.get(), report().c_str()); dirty = true; }
                if (key == SDLK_3 || key == SDLK_w) {
                    current_render_mode = (current_render_mode == 0) ? 1 : 0;
                    SDL_SetWindowTitle(window.get(), report().c_str());
                    dirty = true;
                }
                if (key == SDLK_l) {
                    lighting = !lighting;
                    SDL_SetWindowTitle(window.get(), report().c_str());
                    dirty = true;
                }
                if (key == SDLK_h) {
                    show_hud = !show_hud;
                    SDL_SetWindowTitle(window.get(), report().c_str());
                    dirty = true;
                }
                if (navigate && (key == SDLK_LEFT || key == SDLK_RIGHT)) {
                    if (auto next = navigate(key == SDLK_RIGHT ? 1 : -1)) {
                        view = std::move(*next);
                        camera.reset();
                        SDL_SetWindowTitle(window.get(), report().c_str());
                        std::cout << report() << '\n';
                        dirty = true;
                    }
                }
            }
        } while (SDL_PollEvent(&event));
    }
    return 0;
}
} // namespace

int run_viewer(const Project& project, const ViewerOptions& options) {
    std::vector<const Entry*> resources;
    for (const auto& entry : project.entries()) {
        if (uppercase(entry.filename).ends_with(".WTB")) resources.push_back(&entry);
    }
    if (resources.empty()) throw std::runtime_error("Project contains no WTB mesh resources");
    std::size_t selected = 0;
    if (options.resource) {
        const auto requested = uppercase(*options.resource);
        auto found = std::find_if(resources.begin(), resources.end(), [&](const auto* entry) {
            return uppercase(entry->filename) == requested;
        });
        if (found == resources.end()) throw std::runtime_error("WTB resource not found: " + *options.resource);
        selected = static_cast<std::size_t>(found - resources.begin());
    } else {
        const auto found = std::find_if(resources.begin(), resources.end(), [](const auto* entry) {
            return uppercase(entry->filename) == "MD1_HEAD.WTB";
        });
        if (found != resources.end()) selected = static_cast<std::size_t>(found - resources.begin());
    }
    Geometry model;
    for (std::size_t attempts = 0;; ++attempts) {
        try { model = geometry(project, *resources[selected]); break; }
        catch (const std::exception& e) {
            if (options.resource || attempts + 1 >= resources.size()) throw;
            std::cerr << "Skipping " << resources[selected]->filename << ": " << e.what() << '\n';
            selected = (selected + 1) % resources.size();
        }
    }
    auto navigate = [&](int direction) -> std::optional<View> {
        auto candidate = selected;
        for (std::size_t attempts = 0; attempts < resources.size(); ++attempts) {
            candidate = direction > 0 ? (candidate + 1) % resources.size() :
                (candidate + resources.size() - 1) % resources.size();
            try {
                auto next = geometry(project, *resources[candidate]);
                selected = candidate;
                return View{std::move(next), resources[candidate]->filename};
            } catch (const std::exception& e) {
                std::cerr << "Skipping " << resources[candidate]->filename << ": " << e.what() << '\n';
            }
        }
        return std::nullopt;
    };
    const auto materials = load_scene_materials(project, nullptr);
    const auto font = load_default_font(project);
    return display_view({std::move(model), resources[selected]->filename}, options, materials, font, navigate);
}

Geometry build_geometry_from_scene(const Scene& scene) {
    Geometry model;
    for (const auto& object : scene.objects) {
        if (object.hidden) continue; // Hidden GT rubble object until intact structure is destroyed
        for (const auto& mesh : object.meshes) {
            DisplayMesh display;
            display.vertices.reserve(mesh.vertices.size());
            const auto& r = object.world.rotation;
            for (const auto& raw : mesh.vertices) {
                const auto transformed = object.world.apply({
                    static_cast<float>(raw.x) * object.scale.x,
                    static_cast<float>(raw.y) * object.scale.y,
                    static_cast<float>(raw.z) * object.scale.z});
                const float nx = static_cast<float>(raw.normal_x);
                const float ny = static_cast<float>(raw.normal_y);
                const float nz = static_cast<float>(raw.normal_z);
                const double rot_nx = r[0] * nx + r[1] * ny + r[2] * nz;
                const double rot_ny = r[3] * nx + r[4] * ny + r[5] * nz;
                const double rot_nz = r[6] * nx + r[7] * ny + r[8] * nz;
                display.vertices.emplace_back(
                    Vec3{transformed.x, transformed.y, transformed.z},
                    Vec3{rot_nx, rot_ny, rot_nz},
                    static_cast<double>(raw.u),
                    static_cast<double>(raw.v));
            }
            display.faces = mesh.faces;
            model.meshes.push_back(std::move(display));
        }
    }
    if (!model.meshes.empty()) {
        fit_geometry(model);
    }
    return model;
}


int run_scene_viewer(const Project& project, const Entry& entry, const ViewerOptions& options) {
    Scene scene;
    bool is_world_scene = false;
    try {
        scene = load_scene(project, entry, options.representation);
    } catch (...) {
        scene = load_world_scene(project, entry, options.representation);
        is_world_scene = true;
    }
    if (scene.objects.empty()) {
        throw std::runtime_error("BWD scene produced no renderable objects: " + entry.filename);
    }
    auto model = build_geometry_from_scene(scene);
    for (const auto& limitation : scene.limitations) std::cerr << "Scene limitation: " << limitation << '\n';
    const auto materials = load_scene_materials(project, &entry);
    const auto font = load_default_font(project);
    const auto anim = load_scene_animation(project, scene);
    float anim_phase = 0.0f;
    Navigate anim_nav;
    if (anim) {
        anim_nav = [&](int dir) -> std::optional<View> {
            anim_phase += static_cast<float>(dir) * (1.0f / 12.0f);
            apply_walk_cycle_pose(scene, *anim, anim_phase);
            return View{build_geometry_from_scene(scene),
                        entry.filename + " (walk phase " + std::to_string(anim_phase) + ")"};
        };
    }
    const std::string label = entry.filename + (is_world_scene ? " (world scene " : " (representation ") +
        std::to_string(options.representation) + ")";
    return display_view({std::move(model), label}, options, materials, font, anim_nav);
}

namespace {

// A PC keyboard key as Windows reports it: set-1 scancode with the extended flag (lParam bits
// 16..24, FUN_100371d0), virtual key (wParam, FUN_10037120) and MapVirtualKey(vk, 2) character.
struct PcKey {
    std::uint8_t scancode{};
    bool extended{};
    std::uint8_t vk{};
    char character{};
};

std::optional<PcKey> pc_key(SDL_Scancode code) {
    if (code >= SDL_SCANCODE_A && code <= SDL_SCANCODE_Z) {
        static constexpr std::uint8_t kLetters[26] = {0x1e, 0x30, 0x2e, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17,
            0x24, 0x25, 0x26, 0x32, 0x31, 0x18, 0x19, 0x10, 0x13, 0x1f, 0x14, 0x16, 0x2f, 0x11, 0x2d, 0x15, 0x2c};
        const auto i = static_cast<int>(code - SDL_SCANCODE_A);
        return PcKey{kLetters[i], false, static_cast<std::uint8_t>('A' + i), static_cast<char>('A' + i)};
    }
    if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_0) {
        const auto i = static_cast<int>(code - SDL_SCANCODE_1); // 1..9, 0
        const char c = i == 9 ? '0' : static_cast<char>('1' + i);
        return PcKey{static_cast<std::uint8_t>(0x02 + i), false, static_cast<std::uint8_t>(c), c};
    }
    if (code >= SDL_SCANCODE_F1 && code <= SDL_SCANCODE_F10) {
        const auto i = static_cast<int>(code - SDL_SCANCODE_F1);
        return PcKey{static_cast<std::uint8_t>(0x3b + i), false, static_cast<std::uint8_t>(0x70 + i), 0};
    }
    switch (code) {
    case SDL_SCANCODE_ESCAPE: return PcKey{0x01, false, 0x1b, 0x1b};
    case SDL_SCANCODE_MINUS: return PcKey{0x0c, false, 0xbd, '-'};
    case SDL_SCANCODE_EQUALS: return PcKey{0x0d, false, 0xbb, '='};
    case SDL_SCANCODE_BACKSPACE: return PcKey{0x0e, false, 0x08, 0x08};
    case SDL_SCANCODE_TAB: return PcKey{0x0f, false, 0x09, 0x09};
    case SDL_SCANCODE_LEFTBRACKET: return PcKey{0x1a, false, 0xdb, '['};
    case SDL_SCANCODE_RIGHTBRACKET: return PcKey{0x1b, false, 0xdd, ']'};
    case SDL_SCANCODE_RETURN: return PcKey{0x1c, false, 0x0d, 0x0d};
    case SDL_SCANCODE_LCTRL: return PcKey{0x1d, false, 0x11, 0};
    case SDL_SCANCODE_SEMICOLON: return PcKey{0x27, false, 0xba, ';'};
    case SDL_SCANCODE_APOSTROPHE: return PcKey{0x28, false, 0xde, '\''};
    case SDL_SCANCODE_GRAVE: return PcKey{0x29, false, 0xc0, '`'};
    case SDL_SCANCODE_LSHIFT: return PcKey{0x2a, false, 0x10, 0};
    case SDL_SCANCODE_BACKSLASH: return PcKey{0x2b, false, 0xdc, '\\'};
    case SDL_SCANCODE_COMMA: return PcKey{0x33, false, 0xbc, ','};
    case SDL_SCANCODE_PERIOD: return PcKey{0x34, false, 0xbe, '.'};
    case SDL_SCANCODE_SLASH: return PcKey{0x35, false, 0xbf, '/'};
    case SDL_SCANCODE_RSHIFT: return PcKey{0x36, false, 0x10, 0};
    case SDL_SCANCODE_KP_MULTIPLY: return PcKey{0x37, false, 0x6a, '*'};
    case SDL_SCANCODE_LALT: return PcKey{0x38, false, 0x12, 0};
    case SDL_SCANCODE_SPACE: return PcKey{0x39, false, 0x20, ' '};
    case SDL_SCANCODE_CAPSLOCK: return PcKey{0x3a, false, 0x14, 0};
    case SDL_SCANCODE_NUMLOCKCLEAR: return PcKey{0x45, true, 0x90, 0};
    case SDL_SCANCODE_PAUSE: return PcKey{0x45, false, 0x13, 0};
    case SDL_SCANCODE_SCROLLLOCK: return PcKey{0x46, false, 0x91, 0};
    case SDL_SCANCODE_KP_7: return PcKey{0x47, false, 0x67, 0};
    case SDL_SCANCODE_KP_8: return PcKey{0x48, false, 0x68, 0};
    case SDL_SCANCODE_KP_9: return PcKey{0x49, false, 0x69, 0};
    case SDL_SCANCODE_KP_MINUS: return PcKey{0x4a, false, 0x6d, '-'};
    case SDL_SCANCODE_KP_4: return PcKey{0x4b, false, 0x64, 0};
    case SDL_SCANCODE_KP_5: return PcKey{0x4c, false, 0x65, 0};
    case SDL_SCANCODE_KP_6: return PcKey{0x4d, false, 0x66, 0};
    case SDL_SCANCODE_KP_PLUS: return PcKey{0x4e, false, 0x6b, '+'};
    case SDL_SCANCODE_KP_1: return PcKey{0x4f, false, 0x61, 0};
    case SDL_SCANCODE_KP_2: return PcKey{0x50, false, 0x62, 0};
    case SDL_SCANCODE_KP_3: return PcKey{0x51, false, 0x63, 0};
    case SDL_SCANCODE_KP_0: return PcKey{0x52, false, 0x60, 0};
    case SDL_SCANCODE_KP_PERIOD: return PcKey{0x53, false, 0x6e, '.'};
    case SDL_SCANCODE_NONUSBACKSLASH: return PcKey{0x56, false, 0xe2, '\\'};
    case SDL_SCANCODE_F11: return PcKey{0x57, false, 0x7a, 0};
    case SDL_SCANCODE_F12: return PcKey{0x58, false, 0x7b, 0};
    case SDL_SCANCODE_KP_ENTER: return PcKey{0x1c, true, 0x0d, 0x0d};
    case SDL_SCANCODE_RCTRL: return PcKey{0x1d, true, 0x11, 0};
    case SDL_SCANCODE_KP_DIVIDE: return PcKey{0x35, true, 0x6f, '/'};
    case SDL_SCANCODE_RALT: return PcKey{0x38, true, 0x12, 0};
    case SDL_SCANCODE_HOME: return PcKey{0x47, true, 0x24, 0};
    case SDL_SCANCODE_UP: return PcKey{0x48, true, 0x26, 0};
    case SDL_SCANCODE_PAGEUP: return PcKey{0x49, true, 0x21, 0};
    case SDL_SCANCODE_LEFT: return PcKey{0x4b, true, 0x25, 0};
    case SDL_SCANCODE_RIGHT: return PcKey{0x4d, true, 0x27, 0};
    case SDL_SCANCODE_END: return PcKey{0x4f, true, 0x23, 0};
    case SDL_SCANCODE_DOWN: return PcKey{0x50, true, 0x28, 0};
    case SDL_SCANCODE_PAGEDOWN: return PcKey{0x51, true, 0x22, 0};
    case SDL_SCANCODE_INSERT: return PcKey{0x52, true, 0x2d, 0};
    case SDL_SCANCODE_DELETE: return PcKey{0x53, true, 0x2e, 0};
    default: return std::nullopt;
    }
}

// FUN_10037120: the key word with CTRL 0x100, ALT 0x400 and SHIFT 0x200 from GetKeyState.
std::uint16_t native_key_word(const PcKey& key, Uint16 mod) {
    std::uint16_t word = native_virtual_key_word(key.vk, key.character);
    if (word == 0) return 0;
    if (mod & KMOD_CTRL) word |= kNativeKeyCtrl;
    if (mod & KMOD_ALT) word |= 0x400;
    if (mod & KMOD_SHIFT) word |= 0x200;
    return word;
}

// The modern controls' side of a play frame (ControlScheme::Modern): keys and mouse buttons go
// through ModernControls. Keys it forwards reach NativeInput as key bits only, since every key
// word is queued by ModernControls on the press with the command it resolved; the cursor is
// never fed to the mouse device, whose torso axes therefore stay still.
class ModernPlayInput {
public:
    ModernPlayInput(const ControlSettings& settings, NativeInput& input, const InputMap& keymap)
        : controls_(settings), input_(input), keymap_(keymap) {}

    void key(SDL_Scancode code, bool down, const NativeOverlayState& overlays) {
        const auto pc = pc_key(code);
        const auto input = static_cast<ModernInput>(code);
        if (!down) {
            if (controls_.release(input) && pc) input_.key_up(pc->scancode, pc->extended, 0);
            return;
        }
        const auto key_word = [&](std::uint8_t m) -> std::uint16_t {
            if (!pc) return 0;
            return native_key_word(*pc, static_cast<Uint16>(((m & kModernCtrl) ? KMOD_RCTRL : 0) |
                                                            ((m & kModernShift) ? KMOD_LSHIFT : 0) |
                                                            ((m & kModernAlt) ? KMOD_LALT : 0)));
        };
        std::uint16_t word = key_word(controls_.modifiers());
        auto classic = word != 0 ? keymap_.lookup_keycode(word) : CommandId::Unknown;
        bool original = native_menu_takes_key(overlays, word);
        // CTRL-Q quits with either Ctrl, the free look's Left Ctrl too: the original takes
        // EXIT_SIM at any time (FUN_10036440 case 0x59), not only at its prompts.
        if (controls_.held_modifiers() != controls_.modifiers()) {
            const auto quit = key_word(controls_.held_modifiers());
            if (quit != 0 && keymap_.lookup_keycode(quit) == CommandId::ExitSim) {
                word = quit;
                classic = CommandId::ExitSim;
                original = true;
            }
        }
        if (controls_.press(input, word, classic, original) && pc) input_.key_down(pc->scancode, pc->extended);
    }
    void button(Uint8 button, bool down) {
        const auto input = static_cast<ModernInput>(0x200 + button);
        if (down) (void)controls_.press(input);
        else (void)controls_.release(input);
    }
    void wheel(int steps) { controls_.wheel(steps); }
    void motion(float dx, float dy) { controls_.motion(dx, dy); }
    void set_options(const ControlSettings& settings) noexcept { controls_.set_options(settings); }
    [[nodiscard]] bool throttle_decay() const noexcept { return controls_.throttle_decay(); }
    // The original owns the keyboard in its menu, a chat line and the death and mission-over
    // prompts.
    bool update_passthrough(Simulation& sim) {
        const bool passthrough = !sim.native_overlays().input_enabled || sim.native_hud().communication != 0 ||
            sim.net_flow().exit_prompt;
        controls_.set_passthrough(passthrough);
        return passthrough;
    }
    void before_poll(const Simulation& sim) {
        weapons_ = sim.player_weapon_slots();
        ModernFrameContext context;
        context.powered_down = sim.state().shutdown;
        context.twist_limit_deg = static_cast<float>(sim.physics().torso_twist_limit_deg);
        context.heading_deg = sim.state().heading_deg;
        context.weapons = weapons_;
        controls_.before_poll(input_, context);
    }
    void after_poll(Simulation& sim, double seconds) {
        controls_.after_poll(input_, seconds);
        if (controls_.take_default_groups()) default_groups(sim);
    }
    // MechWarrior 5's groups by weapon kind (DEFAULT_WEAPON_GROUPS, and as a mission starts).
    void default_groups(Simulation& sim) {
        const auto groups = modern_default_weapon_groups(sim.player_weapon_slots());
        for (std::size_t n = 0; n < groups.size(); ++n) sim.set_player_weapon_group(n, groups[n]);
    }
    std::pair<std::uint16_t, CommandId> next_key() {
        return controls_.next_key().value_or(std::pair<std::uint16_t, CommandId>{0, CommandId::Unknown});
    }

private:
    ModernControls controls_;
    NativeInput& input_;
    const InputMap& keymap_;
    std::vector<NativeNpcWeaponSlot> weapons_;
};

// The modern controls' effect as a test line: the record's lever and torso targets, the 'Mech's
// twist, heading and position, the look, zoom, shots, heat and the weapon groups.
void print_modern_report(double seconds, const NativeInput& input, const Simulation& sim) {
    const auto& r = input.record();
    const auto& st = sim.state();
    std::printf("modern t=%.2f throttle=%.3f reverse=%d pan=%.2f tilt=%.2f twist=%.2f pitch=%.2f heading=%.2f "
                "pos=%.0f,%.0f look=%.2f,%.2f zoom=%.2f shots=%d heat=%.0f shutdown=%d groups=",
        seconds, r.f(native_control::kThrottle) * 64.0, r.b(native_control::kReverse), r.f(native_control::kTorsoPan),
        r.f(native_control::kTorsoTilt), st.torso_twist_deg, st.torso_pitch_deg, st.heading_deg, st.pos_x, st.pos_z,
        r.f(native_control::kPilotPan), r.f(native_control::kPilotTilt), r.f(native_control::kZoomFactor),
        sim.mission_stats().player_shots, st.current_heat, st.shutdown ? 1 : 0);
    for (const auto& slot : sim.player_weapon_slots())
        if (slot.weapon) std::printf("%d", slot.group + 1);
    std::printf("\n");
}

// GIDDI\<name>.std beside MW2.PRJ (Windows paths ignore case).
std::optional<std::string> read_case_insensitive(const std::filesystem::path& directory,
                                                 std::vector<std::string> parts) {
    std::filesystem::path at = directory;
    for (const auto& part : parts) {
        std::error_code ec;
        std::optional<std::filesystem::path> found;
        for (const auto& entry : std::filesystem::directory_iterator(at, ec)) {
            std::string a = entry.path().filename().string(), b = part;
            std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return std::tolower(c); });
            std::transform(b.begin(), b.end(), b.begin(), [](unsigned char c) { return std::tolower(c); });
            if (a == b) { found = entry.path(); break; }
        }
        if (!found) return std::nullopt;
        at = *found;
    }
    std::ifstream in(at, std::ios::binary);
    if (!in) return std::nullopt;
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// FirstInputs (FUN_10038c40): INPUT.MAP, then the opened devices' GIDDI .std files.
NativeInput load_native_input(const ViewerOptions& options, int joysticks) {
    NativeInput input(joysticks);
    std::optional<std::string> map;
    if (options.input_map) {
        std::ifstream in(*options.input_map, std::ios::binary);
        if (!in) throw std::runtime_error("cannot read " + options.input_map->string());
        map = std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    } else if (options.game_directory) {
        map = read_case_insensitive(*options.game_directory, {"INPUT.MAP"});
    }
    if (!map) return input;
    std::string error;
    const auto standard = [&](std::string_view device) -> std::optional<std::string> {
        if (!options.game_directory) return std::nullopt;
        return read_case_insensitive(*options.game_directory, {"GIDDI", std::string(device) + ".std"});
    };
    if (!input.load(*map, standard, &error)) throw std::runtime_error(error);
    return input;
}

// --network-loopback: the player (slot 0, DPID 1, master) and a scripted remote (slot 1,
// DPID 2) share a NativeLoopbackNetwork. The remote stands still, sends GO and DA records
// and answers chat; it exercises the game-side flow, not a second simulation.
struct LoopbackPlay {
    NativeLoopbackNetwork hub{2};
    std::unique_ptr<NativeNetSession> local_session{hub.endpoint(0)};
    std::unique_ptr<NativeNetSession> peer_session{hub.endpoint(1)};
    NativeNetGame local;
    NativeNetGame peer;
    NativeNetStart start{2, 0};
    NativeNetMechState peer_state;
    std::int64_t peer_ticks{};

    LoopbackPlay(Simulation& sim, const std::optional<std::filesystem::path>& directory)
        : local(*local_session, 2, sim.simulation_ticks()), peer(*peer_session, 2, sim.simulation_ticks()) {
        std::vector<std::uint8_t> file;
        if (directory) {
            std::ifstream in(*directory / std::string(kNativeNetConfigName), std::ios::binary);
            file.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        sim.set_network(true, local.role(), native_game_config(file, 1), local.player_slot(), 2);
        sim.net_mechs()[0] = {true, 1, 0, 0, "Player"};
        sim.net_mechs()[1] = {true, 1, 0, 1, "Loopback"};
        for (auto* game : {&local, &peer}) {
            game->players()[0].name = "Player";
            game->players()[1].name = "Loopback";
            game->players()[1].alliance = 1;
        }
        peer_state.slot = 1;
        peer_state.flags = 2;
        const auto& state = sim.state();
        peer_state.position = {static_cast<std::int32_t>(state.pos_x), static_cast<std::int32_t>(state.pos_y),
            static_cast<std::int32_t>(state.pos_z) + 400};
    }

    // One SimMain pass: start gate, FUN_10032700 for both ends, then FUN_100360a0.
    NativeNetFrameResult frame(Simulation& sim, std::uint16_t key = 0, CommandId command = CommandId::Unknown) {
        const std::int64_t clock = sim.simulation_ticks();
        native_net_pass_begin(start, sim.net_flow(), true, clock);
        std::int64_t ticks = clock;
        const std::array<bool, kNativeObjectCount> objects{};
        std::vector<NativeNetEvent> events;
        // DAT_1008d4b0 ("WE") and this update's FUN_10033e50 contacts ("CO").
        local.fire_weapons(sim.take_fired_weapons());
        for (const auto& [slot, values] : sim.take_collision_packets()) local.send_collision(slot, values);
        local.update(clock, ticks, sim.network_state(), objects, events);
        // FUN_10033330: each remote slot's newest "DA" record onto its mover.
        for (std::int32_t slot = 0; slot < 8; ++slot) {
            const auto& p = local.players()[static_cast<std::size_t>(slot)];
            if (slot != local.player_slot() && p.present && p.state) (void)sim.apply_remote_state(slot, *p.state);
        }
        start.bits |= local.start_bit();
        sim.set_network_role(local.role());
        for (const auto& e : events) {
            const auto slot = static_cast<std::size_t>(std::clamp(e.slot, 0, 7));
            if (e.kind == NativeNetEvent::Kind::Notice)
                sim.hud_text().show(e.notice.text, 1, e.notice.ticks, e.notice.priority, clock);
            else if (e.kind == NativeNetEvent::Kind::Kill)
                native_net_credit(sim.net_score(), e.kill, local.player_slot());
            else if (e.kind == NativeNetEvent::Kind::Lost)
                sim.net_mechs()[slot].flags = static_cast<std::uint16_t>(sim.net_mechs()[slot].flags | 0x4800);
            else if (e.kind == NativeNetEvent::Kind::Rejoined)
                sim.net_mechs()[slot].flags = static_cast<std::uint16_t>(sim.net_mechs()[slot].flags & 0xb7ff);
            else if (e.kind == NativeNetEvent::Kind::Weapons) sim.fire_remote_weapons(e.slot, e.weapons); // FUN_10033db0
            else if (e.kind == NativeNetEvent::Kind::Collision) sim.apply_remote_collision(e.slot, e.collision); // FUN_10033f60
        }
        std::vector<NativeNetEvent> replies;
        peer_state.tick = static_cast<std::uint32_t>(clock);
        peer.update(clock, peer_ticks, peer_state, objects, replies);
        for (const auto& e : replies)
            if (e.kind == NativeNetEvent::Kind::Notice && e.sound == 0xdc) peer.send_chat({-1, "Roger.", ""});
        auto out = sim.native_frame(key, command);
        if (out.chat) local.send_chat(*out.chat);
        native_net_pass_end(start);
        return out;
    }
};

} // namespace

int run_playable_sim(const Project& project, const Entry& world_entry, const Entry& mek_entry,
                     const ViewerOptions& options, int max_ticks, bool fire) {
    std::cout << "player mech: " << mek_entry.filename << '\n';
    // FUN_10007d10 (StartSupanim): the loading screen stays up while the mission loads.
    const auto launch = options.game_directory
        ? render_launch_screen(*options.game_directory, options.launch_picture, options.network_loopback,
                               options.launch_animation)
        : std::nullopt;
    if (options.launch_screenshot) {
        if (!launch) throw std::runtime_error("no loading screen picture");
        std::vector<std::uint8_t> pixels = launch->rgb;
        Surface shot(SDL_CreateRGBSurfaceWithFormatFrom(pixels.data(), LaunchScreen::kWidth, LaunchScreen::kHeight, 24,
            LaunchScreen::kWidth * 3, SDL_PIXELFORMAT_RGB24), SDL_FreeSurface);
        if (!shot || SDL_SaveBMP(shot.get(), options.launch_screenshot->string().c_str()) != 0) sdl_error("Save loading screenshot");
    }
    // An interactive run opens its window now, so the picture shows during the load. Video
    // stays initialised until after the window is destroyed (declared first, destroyed last).
    struct EarlyVideo { bool on{}; ~EarlyVideo() { if (on) SDL_QuitSubSystem(SDL_INIT_VIDEO); } } early_video;
    Window window(nullptr, SDL_DestroyWindow);
    Renderer renderer(nullptr, SDL_DestroyRenderer);
#ifdef MECH2_HAS_VULKAN
    // The GPU renderer (declared after the window, so it goes first): the interactive window's
    // frames by default, or offscreen for screenshots with --renderer vulkan.
    std::unique_ptr<VulkanRenderer> gpu;
#else
    if (options.renderer == "vulkan") throw std::runtime_error("this build has no Vulkan renderer");
#endif
    [[maybe_unused]] const bool gpu_presents = !options.screenshot; // Read only with MECH2_HAS_VULKAN.
    if (!options.screenshot) {
        if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) sdl_error("Initialize SDL video");
        early_video.on = true;
#ifdef MECH2_HAS_VULKAN
        if (options.renderer == "auto" || options.renderer == "vulkan") {
            window.reset(SDL_CreateWindow("MechWarrior 2", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                          options.width, options.height, play_window_flags(options) | SDL_WINDOW_VULKAN));
            try {
                if (!window) throw std::runtime_error(std::string("no Vulkan window: ") + SDL_GetError());
                SDL_Window* vulkan_window = window.get();
                VulkanPresentTarget target;
                unsigned count = 0;
                if (!SDL_Vulkan_GetInstanceExtensions(vulkan_window, &count, nullptr))
                    throw std::runtime_error(SDL_GetError());
                std::vector<const char*> names(count);
                SDL_Vulkan_GetInstanceExtensions(vulkan_window, &count, names.data());
                for (const auto* name : names) target.instance_extensions.emplace_back(name);
                target.create_surface = [vulkan_window](void* instance) -> std::uint64_t {
                    VkSurfaceKHR surface = VK_NULL_HANDLE;
                    if (!SDL_Vulkan_CreateSurface(vulkan_window, static_cast<VkInstance>(instance), &surface)) return 0;
                    return reinterpret_cast<std::uint64_t>(surface);
                };
                target.drawable_size = [vulkan_window] {
                    int w = 0, h = 0;
                    SDL_Vulkan_GetDrawableSize(vulkan_window, &w, &h);
                    return std::pair<int, int>{w, h};
                };
                gpu = std::make_unique<VulkanRenderer>(&target);
                std::cout << "renderer: Vulkan on " << gpu->device_name() << '\n';
                if (!gpu->pixel_exact())
                    std::cout << "renderer: no conservative rasterisation on this device; pixels on triangle edges can "
                                 "differ from the software renderer's (--renderer software draws those)\n";
            } catch (const std::exception& error) {
                if (options.renderer == "vulkan") throw;
                std::cerr << "renderer: Vulkan unavailable (" << error.what() << "); drawing in software\n";
                gpu.reset();
                window.reset();
            }
        }
        if (!gpu) {
#endif
        window.reset(SDL_CreateWindow("MechWarrior 2", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                      options.width, options.height, play_window_flags(options)));
        if (!window) sdl_error("Create play window");
        renderer.reset(SDL_CreateRenderer(window.get(), -1, SDL_RENDERER_SOFTWARE));
        if (!renderer) sdl_error("Create play renderer");
#ifdef MECH2_HAS_VULKAN
        }
#endif
    }
#ifdef MECH2_HAS_VULKAN
    else if (options.renderer == "vulkan") {
        gpu = std::make_unique<VulkanRenderer>(); // Offscreen: each frame is read back for the screenshots.
        std::cout << "renderer: Vulkan offscreen on " << gpu->device_name() << '\n';
    }
#endif
    const auto present_launch = [&](const LaunchScreen& screen) {
#ifdef MECH2_HAS_VULKAN
        if (gpu && gpu_presents) {
            gpu->present_picture(LaunchScreen::kWidth, LaunchScreen::kHeight, screen.rgb);
            SDL_PumpEvents();
            return;
        }
#endif
        if (!renderer) return;
        std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> picture(SDL_CreateTexture(renderer.get(),
            SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STATIC, LaunchScreen::kWidth, LaunchScreen::kHeight), SDL_DestroyTexture);
        if (!picture) return;
        SDL_UpdateTexture(picture.get(), nullptr, screen.rgb.data(), LaunchScreen::kWidth * 3);
        SDL_SetRenderDrawColor(renderer.get(), 0, 0, 0, 255);
        SDL_RenderClear(renderer.get());
        const auto target = fitted_rect(renderer.get(), LaunchScreen::kWidth, LaunchScreen::kHeight);
        SDL_RenderCopy(renderer.get(), picture.get(), nullptr, &target);
        SDL_RenderPresent(renderer.get());
        SDL_PumpEvents();
    };
    if (launch) present_launch(*launch);
    // 0x10008090 (NativeLaunchTimer): the port loads on this thread, so the timer ticks at the
    // steps of the load. DAT_1017ecf0 outlives a mission, as the timer state does here.
    static NativeLaunchTimer launch_timer;
    launch_timer.next = 0.33;
    const auto launch_start = std::chrono::steady_clock::now();
    const auto launch_tick = [&] {
        if (!launch || !window || !options.game_directory) return;
        const double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - launch_start).count();
        for (const auto frame : launch_timer.advance(now))
            if (const auto screen = render_launch_screen(*options.game_directory, options.launch_picture,
                    options.network_loopback, options.launch_animation, frame))
                present_launch(*screen);
    };
    const auto chunks = parse_bwd(project.data(world_entry));
    const auto loadout = decode_mek(project.data(mek_entry));

    PlanetEnvironment planet;
    ClimateEnvironment climate;
    ViewportView view_chunk;
    SunLight sun;
    MissionInit mission_init;
    std::vector<MissionObjective> objectives;
    std::optional<std::uint16_t> mission_palette;
    std::array<std::int16_t, 20> palette_slots{};
    std::int32_t start_phase = -1, start_day = 0;
    std::optional<LightingTable> lighting_table;
    // Environment and palette chunks usually live in included BWDs, rather
    // than the mission's top-level document. Follow the archive's own graph.
    walk_bwd(project, world_entry, {}, [&](const BwdSource&, const Chunk& c, std::size_t) {
        if (c.tag == "PLNT") planet = decode_plnt(c.payload);
        else if (c.tag == "CLIM") climate = decode_clim(c.payload);
        else if (c.tag == "VIEW") view_chunk = decode_view(c.payload);
        else if (c.tag == "LITE") sun = decode_lite(c.payload);
        else if (c.tag == "LTBL") lighting_table = decode_ltbl(c.payload);
        else if (c.tag == "PALG" && c.payload.size() >= 2) {
            mission_palette = static_cast<std::uint16_t>(c.payload[0] | (std::uint16_t(c.payload[1]) << 8));
            // FUN_1003bb70: 16 int16 palette IDs (slots 0..15) then four more (16..19).
            for (std::size_t i = 0; i < palette_slots.size() && i * 2 + 1 < c.payload.size(); ++i)
                palette_slots[i] = static_cast<std::int16_t>(c.payload[i * 2] | (c.payload[i * 2 + 1] << 8));
        }
    });
    for (const auto& c : chunks) {
        if (c.tag == "INIT" && c.payload.size() >= 14) { // INIT +8 start phase, +12 day (FUN_1003bb70).
            start_phase = static_cast<std::int32_t>(c.payload[8] | (c.payload[9] << 8) | (c.payload[10] << 16) |
                (static_cast<std::uint32_t>(c.payload[11]) << 24));
            start_day = static_cast<std::int16_t>(c.payload[12] | (c.payload[13] << 8));
        }
        if (c.tag == "INIT") mission_init = decode_init(c.payload);
        else if (c.tag == "OBJL") objectives.push_back(decode_objl(c.payload));
    }

    // Native sound runtime (SNDS + TABL:11) and the mission's CD track (MUSI -> MUS).
    NativeSoundRuntime sound;
    sound.load(project);
    if (options.game_directory) sound.load_loose_voices(*options.game_directory); // FUN_10008dc0
    launch_tick();
    const auto music_track = native_music_track(project, native_mission_music(project, world_entry));
    std::cout << "cd track " << music_track << '\n'; // FUN_10030a20's MCI play at mission start.
    Simulation sim;
    sim.attach_sound(&sound);
    sim.set_mission_power_up(true);
    sim.set_ai_pilot(options.ai_pilot);
    // FUN_1000b3d0 at 0x10009b30: SimMain writes the player team's results as it exits.
    // FUN_10044580 at 0x10009ae3: MW2CAR.CFG's statistics block, earlier in the same exit.
    const auto write_mission_results = [&] {
        const auto write = [](const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
            std::ofstream out(path, std::ios::binary);
            if (!out) throw std::runtime_error("cannot write " + path.string());
            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        };
        if (options.mission_stats) write(*options.mission_stats, encode_mission_stats(sim.mission_stats()));
        if (options.mission_results)
            write(*options.mission_results, encode_mission_results(native_mission_results(sim.native_orders())));
        if (options.sound_config_out)
            write(*options.sound_config_out, native_sound_config_after(options.sound_config, sim.native_overlays()));
    };
    const auto chassis = options.player_model ? load_chassis_physics(project, *options.player_model)
                                              : load_mech_chassis(project, mek_entry);
    sim.init_mech(loadout, chassis.physics);
    sim.init_environment(planet, climate, view_chunk);
    std::cout << "view distance " << view_chunk.far_distance << '\n'; // Camera +0x40, from VIEW.
    sim.bind_player_model(project, *chassis.model);
    launch_tick();
    sim.mission_manager().init(mission_init);
    for (const auto& obj : objectives) sim.mission_manager().add_objective(obj);
    sim.ai_manager().set_ait_tables(load_all_ait_tables(project));
    launch_tick();


    // The EYEO node supplies the eye in chassis coordinates and native world
    // units. Never normalize world geometry as the inspection viewer does.
    auto player_scene = load_scene(project, *chassis.model, 0);
    seat_mover_root_parts(player_scene);
    launch_tick();
    const auto eye_node = std::find_if(player_scene.objects.begin(), player_scene.objects.end(),
        [&](const auto& object) { return object.id == player_scene.eye_object_id; });
    if (eye_node == player_scene.objects.end()) throw std::runtime_error("Chassis has no EYEO camera node");
    const auto eye_offset = eye_node->world.translation;
    // FUN_1002d240: the eye is the EYEO node's animated world position. The model's root
    // parts stand at the mover (seat_mover_root_parts); the static offset is the fallback.
    const auto player_eye = [&](const MechSimState& state) {
        if (const auto node = sim.player_node_position(eye_node->raw_id)) return *node;
        return math::make_transform({state.torso_pitch_deg, state.heading_deg + state.torso_twist_deg, 0},
            {state.pos_x, state.pos_y, state.pos_z}).apply(eye_offset);
    };
    BwdWalkOptions walk;
    walk.player_model = chassis.model->name;
    auto world_scene = load_world_scene(project, world_entry, options.representation, walk);
    launch_tick();
    {
        // Every walked document's TSK chunks, with ids through its object base. Loaded
        // before bind_world_scene, which seeds the object base positions.
        std::vector<SceneTask> tasks;
        for (const auto& record : world_scene.task_records) {
            auto task = parse_tsk_chunk(std::span<const std::uint8_t>(record.payload));
            task.object_id = static_cast<std::int32_t>(record.object_base + static_cast<std::int16_t>(task.object_id));
            task.chunk = record.chunk;
            tasks.push_back(std::move(task));
        }
        sim.task_runner().load_tasks(std::move(tasks));
    }
    sim.set_formation_overrides(options.player_formation, options.other_formation);
    sim.bind_world_scene(&world_scene, project);
    launch_tick();
    auto materials = load_scene_materials(project, &world_entry);
    launch_tick();
    if (lighting_table) {
        auto id = lighting_table->table_id;
        if (id < 0) {
            // FUN_10025c20 resolves symbolic LUMA references through TABL:13.
            for (const auto& entry : project.entries()) {
                if (entry.category != "TABL" || entry.id != 13) continue;
                const auto directory = parse_tabl_directory(project.data(entry));
                if (const auto resolved = directory.find(lighting_table->table_name)) id = static_cast<std::int16_t>(*resolved);
            }
        }
        const auto entry = std::find_if(project.entries().begin(), project.entries().end(), [&](const auto& e) {
            return e.category == "LUMA" && e.id == static_cast<std::uint16_t>(id);
        });
        if (entry == project.entries().end()) throw std::runtime_error("Missing LTBL light table");
        materials.luma_table = parse_luma_table(project.data(*entry), entry->filename);
    }
    if (mission_palette) {
        const auto entry = std::find_if(project.entries().begin(), project.entries().end(), [&](const auto& e) {
            return e.category == "PAL" && e.id == *mission_palette;
        });
        if (entry == project.entries().end()) throw std::runtime_error("Missing PALG mission palette");
        materials.palette = decode_pal(project.data(*entry));
        materials.palette_floats = build_palette_float_table(materials.palette);
    }
    // FUN_10008260 day clock and FUN_1002a910 palette fade over the PALG slots.
    auto raw_palette = [&](std::int16_t id) -> std::vector<std::uint8_t> {
        for (const auto& e : project.entries())
            if (e.category == "PAL" && e.id == static_cast<std::uint16_t>(id)) {
                const auto data = project.data(e);
                return {data.begin(), data.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(768, data.size()))};
            }
        return {};
    };
    auto day_clock = NativeDayClock::start(planet.day_period_seconds, planet.days_per_year, start_phase, start_day);
    NativePaletteFade palette_fade;
    // FUN_1002ac00 at mission start: PAL 1 (ALLBLK) on the display and slot 16 (DAT_10182764 /
    // DAT_10182770), without FUN_1002a860, so the float table DAT_10086880 (the flat faces'
    // colours, FUN_10026f90) stays zero until the first fade ends.
    std::uint8_t palette_slot = mission_palette ? 16 : 0; // DAT_10182764
    std::uint8_t loaded_slot = palette_slot;              // DAT_10182770: FUN_1002a820 loads it
    {
        const auto initial = mission_palette ? std::vector<std::uint8_t>(768, 0) : raw_palette(palette_slots[0]);
        palette_fade.start(initial, initial, 0, 1);
        palette_fade.step = palette_fade.steps;
        if (mission_palette) {
            materials.palette = decode_pal(palette_fade.current);
            materials.palette_floats = build_palette_float_table(materials.palette);
        }
    }
    // FUN_1002abe0 -> FUN_1002a970: a fade also selects the polygon light color.
    std::optional<NativeDayClock::Fade> flash_return;     // DAT_10182778 / DAT_1018277c
    // FUN_1002a970: a flash (DAT_10182774) fades to its slot without becoming the base slot
    // DAT_10182764, which the fade back (DAT_10182778) returns to.
    auto begin_fade = [&](const NativeDayClock::Fade& fade, bool base = true) {
        const auto target = raw_palette(palette_slots[fade.slot]);
        if (target.size() != 768) return;
        if (base) palette_slot = loaded_slot = fade.slot;
        const auto from = palette_fade.current;
        palette_fade.start(from, target, fade.ticks, sim.last_elapsed_ticks());
        const auto light = native_light_color(fade.slot);
        materials.light_color_enabled = light.enabled;
        materials.light_color = {light.r, light.g, light.b};
    };
    auto advance_palette = [&]() {
        // Instrument 0 damage (DAT_101124c0 +6 > 0) blocks and cancels night vision.
        const bool instrument0_damaged = sim.native_hud().instrument_damage[kInstrumentPanel] > 0;
        // FUN_1002a970(slot, ticks, 2) (the enolagay blast): one step to the slot; mode 1 (the
        // damage flash) fades there over ticks / 2. Once it completes FUN_1002a910 fades back
        // to the previous slot over `ticks` (mode 2) or ticks / 2 (mode 1).
        // A flash (mode 1 or 2) that arrives while a fade is running is refused: FUN_1002a970
        // has no start palette for it (0x1002a98b..0x1002a9a1) and returns 0.
        const bool fading = palette_fade.active() || flash_return.has_value();
        if (const auto flash = sim.take_palette_flash(); flash && mission_palette && !fading) {
            const auto back = palette_slot;
            const auto elapsed = std::max(1, sim.last_elapsed_ticks());
            const auto half = flash->ticks >> 1;
            begin_fade({flash->slot, flash->mode == 1 ? half : elapsed}, false);
            flash_return = NativeDayClock::Fade{back, flash->mode == 1 ? half : flash->ticks};
        } else if (flash_return && !palette_fade.active()) {
            begin_fade(*flash_return);
            flash_return.reset();
        }
        int toggles = sim.take_night_vision_toggles();
        if (planet.day_period_seconds > 0 && mission_palette) {
            for (; toggles > 0; --toggles) {
                const bool was_on = day_clock.night_vision;
                if (const auto fade = day_clock.toggle_night_vision(instrument0_damaged)) begin_fade(*fade);
                if (!was_on && day_clock.night_vision) sim.report_night_vision();
            }
            if (const auto fade = day_clock.update(sim.simulation_ticks(), instrument0_damaged)) begin_fade(*fade);
        }
        if (!palette_fade.active()) return;
        // FUN_1002a910 steps the display palette (FUN_1005eb30), which a 16-bit display never
        // shows: the 2D fills take their colour from the table FUN_1005f8d6 indexes
        // (0x1019461c), and FUN_1002a860 alone writes it whole (0x1002a8d8), with the float
        // table, when a fade ends with no fade back pending (DAT_10182768 -> FUN_1002a820),
        // from the slot FUN_1002abe0 last set. So the HUD's colours hold through a fade,
        // through a flash and through its fade back (the Terraformer's blast leaves them
        // green), and change at once when a day-clock or night-vision fade ends.
        palette_fade.advance();
        if (!palette_fade.active() && !flash_return) {
            const auto loaded = raw_palette(palette_slots[loaded_slot]);
            if (loaded.size() == 768) {
                materials.palette = decode_pal(loaded);
                materials.palette_floats = build_palette_float_table(materials.palette);
            }
        }
    };
    // FUN_1003bb70 reads CPTF/PITF/VPTF/HUDF only from the model of the mover with +0x10 == 0
    // (0x1003c625..0x1003c790): the paperdoll follows the player's model, not its MEK.
    // Every such mover's model is read in turn, so with two human slots (the disc's EN01STAR.BWD
    // in a Trial of Grievance: a Mad Dog led by a +0x10 == 0 record) the last one's art stands.
    std::string cockpit_model = options.player_model ? options.player_model->filename : mek_entry.filename;
    {
        const GpsUnitPlacement* first = nullptr;
        const GpsUnitPlacement* last = nullptr;
        for (const auto& gps : world_scene.gps_units)
            if (gps.is_ai == 0) { if (!first) first = &gps; last = &gps; }
        if (last && last != first) {
            auto upper = [](std::string text) { for (auto& c : text) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c))); return text; };
            for (const auto& entry : project.entries()) {
                if (entry.category != "BWD") continue;
                if (last->bwd_id >= 0 ? entry.id == static_cast<std::uint16_t>(last->bwd_id) : upper(entry.name) == upper(last->bwd_name)) {
                    cockpit_model = entry.filename;
                    break;
                }
            }
        }
    }
    const auto cockpit = load_cockpit_resources(project, cockpit_model);
    std::cout << "cockpit art " << cockpit_model << '\n';
    launch_tick();
    CockpitRenderOptions render_options;
    render_options.modern_display = options.modern_display;
    render_options.hud_state = &sim.native_hud();
    render_options.hud_random = &sim.native_random();
    // FUN_10027460: SKYGND.PAR is a loose file keyed by the mission name's first 4 bytes.
    NativeSkyGround sky_ground;
    if (options.game_directory) {
        std::ifstream par(*options.game_directory / "SKYGND.PAR", std::ios::binary);
        if (par) {
            const std::string text((std::istreambuf_iterator<char>(par)), std::istreambuf_iterator<char>());
            std::string mission = world_entry.filename;
            std::transform(mission.begin(), mission.end(), mission.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            sky_ground = parse_skygnd_par(text, mission);
        }
    }
    sky_ground.flags.hrzm_band = planet.hrzm_band;
    // FUN_10008fd0: Sky, Ground and Filter from the registry, each 1 when absent.
    NativeGraphicsRegistry graphics_saved;
    if (options.graphics_registry) {
        std::ifstream in(*options.graphics_registry, std::ios::binary);
        if (in) graphics_saved = parse_graphics_registry(std::string((std::istreambuf_iterator<char>(in)), {}));
    }
    sky_ground.textured_sky = graphics_saved.sky.value_or(1) != 0;
    sky_ground.textured_ground = graphics_saved.ground.value_or(1) != 0;
    if (options.graphics_registry)
        std::cout << "graphics: sky " << sky_ground.textured_sky << " ground " << sky_ground.textured_ground
                  << " filter " << graphics_saved.filter.value_or(1) << '\n';
    render_options.sky = &sky_ground;
    for (const auto& gps : world_scene.gps_units) {
        if (gps.is_ai == 0) {
            render_options.player_scene_root = gps.root_object_id;
            break;
        }
    }
    std::optional<LoopbackPlay> loopback;
    if (options.network_loopback) loopback.emplace(sim, options.game_directory);
    InputMap keymap;
    if (options.game_directory) {
        std::ifstream map(*options.game_directory / "GAMEKEY.MAP", std::ios::binary);
        if (map) keymap = InputMap::parse_gamekey_map(std::string((std::istreambuf_iterator<char>(map)),
            std::istreambuf_iterator<char>()));
    }
    // DAT_101824dc for positional sounds: the EYEO eye and the torso yaw; DAT_10182988 is 1
    // in this internal cockpit view.
    auto update_listener = [&]() {
        const auto& state = sim.state();
        sim.set_sound_listener({player_eye(state), state.heading_deg + state.torso_twist_deg, true});
    };
    update_listener();
    render_options.overlays = &sim.native_overlays();
    sim.set_native_debug(options.debug);
    { // Menu getters read engine state: DAT_10182508/0c, and textures the port draws (0x10063a70 falls back to 1).
        auto& engine = sim.native_overlays().engine;
        engine[static_cast<std::size_t>(NativeMenuSetting::FilterTextures)] = graphics_saved.filter.value_or(1);
        engine[static_cast<std::size_t>(NativeMenuSetting::ObjectTextmaps)] = 1;
        engine[static_cast<std::size_t>(NativeMenuSetting::TerrainTextmaps)] = 1;
        engine[static_cast<std::size_t>(NativeMenuSetting::Effects)] = kNativeSoundMaster;
        engine[static_cast<std::size_t>(NativeMenuSetting::Voice)] = kNativeSoundMaster;
        engine[static_cast<std::size_t>(NativeMenuSetting::Music)] = kNativeSoundMaster;
        native_apply_sound_config(engine, options.sound_config); // SimMain's mw2snd.cfg (0x10009112).
    }
    // Port extension: the menu's Resolution, Display and Controls rows, in the window only (native
    // and comparison runs keep the recovered pages).
    const bool port_menu = options.modern_display && !options.screenshot;
    PortMenuSettings port_settings{{options.width, options.height, options.fullscreen}, options.controls};
    if (port_menu) bind_port_menu(sim.native_overlays(), port_settings);
    if (!options.difficulty_config.empty()) sim.set_difficulty_config(options.difficulty_config); // 0x100092e8
    render_options.hud_panels = sim.difficulty_config()[9] != 0; // FUN_1001e3c0: config +9
    std::int64_t camera_clock = sim.simulation_ticks();
    bool scrolling_ground_shown = true; // DAT_1017f7b8
    std::optional<SoftwareFramebuffer> framebuffer;
    using Texture = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;
    SoftwareReplayBackend replay_backend;
    const bool replay_renderer = options.renderer == "replay";
    int image_dumps = 0; // DAT_1018e090: the next mw2NNNN.888.
    auto render_sim_frame = [&](SDL_Renderer* renderer, int width, int height, Texture& texture) {
        if (!framebuffer || framebuffer->width() != width || framebuffer->height() != height)
            framebuffer.emplace(width, height);
        if (renderer && (!texture || [&] {
                int w = 0, h = 0;
                SDL_QueryTexture(texture.get(), nullptr, nullptr, &w, &h);
                return w != width || h != height;
            }())) {
            texture.reset(SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB24,
                                            SDL_TEXTUREACCESS_STREAMING, width, height));
            if (!texture) sdl_error("Create cockpit framebuffer texture");
        }
        const auto& state = sim.state();
        // FUN_1002cde0 once per frame: the EYEO point is FUN_1002d240's subject eye (roll 0).
        auto& view = sim.native_hud().camera;
        const NativeCameraPose eye{player_eye(state), state.torso_pitch_deg, state.heading_deg + state.torso_twist_deg, 0.0f};
        const std::int64_t now = sim.simulation_ticks();
        sim.update_native_camera(eye, now - camera_clock);
        // FUN_10011c30: with terrain textmaps off the SCRG ground is hidden and stops
        // following (DAT_1017f7b8); turning them on shows it again.
        const bool scrolling = sim.native_overlays().engine[static_cast<std::size_t>(NativeMenuSetting::TerrainTextmaps)] != 0;
        if (scrolling != scrolling_ground_shown && world_scene.scrolling_ground >= 0) {
            scrolling_ground_shown = scrolling;
            set_scrolling_ground_visible(world_scene, scrolling);
        }
        // FUN_1002cde0 ends with FUN_10011ad0: the SCRG ground follows the camera.
        if (scrolling_ground_shown && update_scrolling_ground(world_scene, sim.native_hud().camera.camera.position))
            recompute_scene_world_transforms(world_scene);
        // ... then FUN_1002dbd0: the fire and smoke sprites turn to the camera (FUN_10003c70: the map).
        face_scene_sprites(world_scene, sim.native_hud().camera.camera.position, sim.native_hud().radar_layout == 4);
        camera_clock = now;
        CockpitCamera camera;
        camera.set_record(view.camera);
        camera.set_far_clip(view.far_distance); // Camera +0x40: the world's VIEW distance.
        // FUN_10026490 never drops the player's own model: in camera mode 0 (FUN_1002d0a0) it
        // selects REPR 4, the cockpit interior with the window frames (Simulation::
        // update_render_representations), and every other mode uses the distance LOD.
        render_options.ignored_scene_root = -1;
        auto& engine = sim.native_overlays().engine;
        engine[static_cast<std::size_t>(NativeMenuSetting::TexturedSky)] = sky_ground.textured_sky;
        engine[static_cast<std::size_t>(NativeMenuSetting::TexturedGround)] = sky_ground.textured_ground;
        engine[static_cast<std::size_t>(NativeMenuSetting::LightAmplification)] = day_clock.night_vision;
        render_options.display_detail=engine[static_cast<std::size_t>(NativeMenuSetting::DisplayDetail)]?1.0f:2.0f;
        render_options.hide_detail_objects=sim.native_hud().camera.cockpit_view; // DAT_10182988
        render_options.object_density=engine[static_cast<std::size_t>(NativeMenuSetting::ObjectDensity)]!=0;
        render_options.enable_hud=engine[static_cast<std::size_t>(NativeMenuSetting::Hud)]!=0;
        materials.texture_filter=engine[static_cast<std::size_t>(NativeMenuSetting::FilterTextures)]!=0;
        materials.texture_perspective=engine[static_cast<std::size_t>(NativeMenuSetting::DisplayDetail)]!=0;
        materials.texture_disable_mask=static_cast<std::uint16_t>(
            (engine[static_cast<std::size_t>(NativeMenuSetting::ObjectTextmaps)]?0:0x300)|
            (engine[static_cast<std::size_t>(NativeMenuSetting::TerrainTextmaps)]?0:0x800));
        materials.image_enhancement=engine[static_cast<std::size_t>(NativeMenuSetting::ImageEnhancement)]!=0;
        materials.xray=sim.xray();
        materials.texture_table.advance(static_cast<std::uint32_t>(sim.simulation_ticks())); // FUN_1002c150
        sim.refresh_native_menu();
        sim.update_render_representations(view.camera.position,
            camera.focal_length(static_cast<float>(width))/(render_options.display_detail*160.0f),view.mode==0);
        if (replay_renderer) {
            replay_backend.begin_frame(width, height);
            framebuffer->begin_deferred(&replay_backend);
        }
#ifdef MECH2_HAS_VULKAN
        if (gpu) {
            gpu->begin_frame(width, height);
            framebuffer->begin_deferred(gpu.get());
        }
#endif
        // 0x100048db: the camera's light vector is the LITO object's position, in world units
        // where the LITE chunk's own vector is scaled by 1/65536.
        if (const auto light = sim.light_object_position()) {
            sun.dir_x = light->x;
            sun.dir_y = light->y;
            sun.dir_z = light->z;
        }
        if (static const bool trace = std::getenv("MW2_LIGHT_TRACE") != nullptr; trace)
            std::fprintf(stderr, "light tick=%lld dir=%.1f,%.1f,%.1f flags=%d ambient=%d\n",
                static_cast<long long>(sim.simulation_ticks()), sun.dir_x, sun.dir_y, sun.dir_z, sun.light_flags, sun.raw_ambient);
        std::vector<std::pair<std::int32_t, std::size_t>> drawn_levels;
        render_options.drawn_levels = &drawn_levels;
        render_first_person_cockpit(*framebuffer, camera, cockpit, sim, &world_scene,
                                   materials, planet, climate, sun, nullptr, render_options);
        render_options.drawn_levels = nullptr;
        sim.record_drawn_levels(drawn_levels); // The next update's kind-2/7 rays see this frame's levels.
        if (replay_renderer) {
            framebuffer->end_deferred();
            std::copy(replay_backend.frame().rgb().begin(), replay_backend.frame().rgb().end(), framebuffer->rgb().begin());
        }
        // DUMP_GIF (FUN_1003e680): this frame, drawn before the "Image saved" bar starts.
        const bool image_dump = sim.take_image_dump();
#ifdef MECH2_HAS_VULKAN
        if (gpu) {
            framebuffer->end_deferred();
            // The screenshots read the GPU frame; a dumped frame is read instead of shown.
            if (!gpu_presents || image_dump) gpu->finish(framebuffer->rgb());
        }
#endif
        if (image_dump && image_dumps < 1000) { // DAT_1018e090 < 1000.
            const auto path = options.image_dump_dir.value_or(std::filesystem::path{}) / native_image_dump_name(image_dumps++);
            const auto bytes = native_image_dump(width, height, framebuffer->rgb());
            std::ofstream out(path, std::ios::binary); // A file that cannot be opened is skipped (0x1003e6cb).
            if (out) out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            std::cout << "image dump " << path.string() << (out ? "" : " (not written)") << '\n';
        }
        sky_ground.textured_sky = engine[static_cast<std::size_t>(NativeMenuSetting::TexturedSky)] != 0;
        sky_ground.textured_ground = engine[static_cast<std::size_t>(NativeMenuSetting::TexturedGround)] != 0;
        if (options.graphics_registry) { // The setters save each value as the page is accepted.
            using S = NativeMenuSetting;
            NativeGraphicsRegistry now = graphics_saved;
            const auto& written = sim.native_overlays().written;
            const auto take = [&](S setting, std::optional<std::int32_t>& field) {
                if (written & (1u << static_cast<std::uint32_t>(setting))) field = engine[static_cast<std::size_t>(setting)];
            };
            take(S::TexturedSky, now.sky);
            take(S::TexturedGround, now.ground);
            take(S::FilterTextures, now.filter);
            if (!(now == graphics_saved)) {
                std::ofstream(*options.graphics_registry, std::ios::binary) << format_graphics_registry(now);
                graphics_saved = now;
            }
        }
        const bool amplification=engine[static_cast<std::size_t>(NativeMenuSetting::LightAmplification)]!=0;
        if(amplification!=day_clock.night_vision) {
            if(const auto fade=day_clock.set_night_vision(amplification,
                sim.native_hud().instrument_damage[kInstrumentPanel]>0)) begin_fade(*fade);
            if(day_clock.night_vision) sim.report_night_vision();
        }
        (void)sim.apply_menu_action();
        auto settings=sound.settings();
        settings.sfx=engine[static_cast<std::size_t>(NativeMenuSetting::Effects)];
        settings.voice=engine[static_cast<std::size_t>(NativeMenuSetting::Voice)];
        sound.set_settings(settings);
        sim.present_native_audio();
#ifdef MECH2_HAS_VULKAN
        if (gpu && gpu_presents) {
            if (!image_dump) gpu->present();
            return;
        }
#endif
        sdl_check(SDL_UpdateTexture(texture.get(), nullptr, framebuffer->rgb().data(), width * 3), "Update cockpit framebuffer");
        // A frame of another size than the window (a fullscreen --resolution) keeps its aspect.
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        const auto target = fitted_rect(renderer, width, height);
        sdl_check(SDL_RenderCopy(renderer, texture.get(), nullptr, &target), "Present cockpit framebuffer");
        SDL_RenderPresent(renderer);
    };

    if (options.screenshot) {
        AnalogControlState controls;
        controls.throttle = 0.6f;
        controls.rudder = options.jumpjets ? 0.0f : 0.1f;
        controls.jumpjets = options.jumpjets;
        controls.fire_primary = fire;
        Surface surface(SDL_CreateRGBSurfaceWithFormat(0, options.width, options.height, 32, SDL_PIXELFORMAT_ARGB8888), SDL_FreeSurface);
        if (!surface) sdl_error("Create screenshot surface");
        Renderer renderer(SDL_CreateSoftwareRenderer(surface.get()), SDL_DestroyRenderer);
        if (!renderer) sdl_error("Create screenshot renderer");
        Texture texture(nullptr, SDL_DestroyTexture);
        std::optional<NativeInput> input;
        const float step = options.step_seconds; // Real seconds per update (script and shot times).
        // The simulation takes game seconds of 181 ticks; the original's clock advances 181.998
        // ticks a real second (FUN_10008740), which the scripts' wall-clock times assume.
        const float game_step = static_cast<float>(step * kRealToGameSeconds);
        // Actions: 0 down, 1 up, 2 tap, and with the modern controls 3 move (DX DY counts) and
        // 4 wheel (N notches); mouse buttons are ModernInput names (MouseLeft, Mouse4, ...).
        struct ScriptEvent { float seconds{}; int action{}; SDL_Scancode key{}; std::string name; ModernInput mouse{}; float dx{}, dy{}; };
        const bool modern_controls = options.controls.scheme == ControlScheme::Modern;
        std::vector<ScriptEvent> script;
        if (options.input_script) {
            std::ifstream in(*options.input_script);
            if (!in) throw std::runtime_error("cannot read " + options.input_script->string());
            for (std::string line; std::getline(in, line);) {
                if (const auto hash = line.find('#'); hash != std::string::npos) line.resize(hash);
                std::istringstream fields(line);
                ScriptEvent e;
                std::string action;
                if (!(fields >> e.seconds >> action >> e.name)) continue;
                e.action = action == "down" ? 0 : action == "up" ? 1 : action == "tap" ? 2 : action == "move" ? 3
                    : action == "wheel" ? 4 : -1;
                if (e.action >= 3) {
                    try {
                        e.dx = std::stof(e.name);
                        if (e.action == 3 && !(fields >> e.dy)) throw std::invalid_argument("dy");
                    } catch (const std::exception&) {
                        throw std::runtime_error("bad input script line: " + line);
                    }
                    if (!modern_controls) throw std::runtime_error("mouse script lines need --controls modern: " + line);
                    script.push_back(e);
                    continue;
                }
                if (const auto mouse = parse_modern_input(e.name); mouse && *mouse >= modern_input::kMouseLeft) {
                    if (!modern_controls || *mouse >= modern_input::kWheelUp || e.action < 0)
                        throw std::runtime_error("bad input script line (mouse buttons need --controls modern): " + line);
                    e.mouse = *mouse;
                    script.push_back(e);
                    continue;
                }
                // SDL names with spaces ("Left Ctrl") are written with underscores.
                std::string sdl_name = e.name;
                std::replace(sdl_name.begin(), sdl_name.end(), '_', ' ');
                e.key = SDL_GetScancodeFromName(sdl_name.c_str());
                if (const auto key = parse_modern_input(e.name); e.key == SDL_SCANCODE_UNKNOWN && key)
                    e.key = static_cast<SDL_Scancode>(*key); // A MECH2CTL.CFG name ("Keypad7").
                if (e.action < 0 || e.key == SDL_SCANCODE_UNKNOWN || !pc_key(e.key))
                    throw std::runtime_error("bad input script line: " + line);
                script.push_back(e);
            }
            std::stable_sort(script.begin(), script.end(), [](const auto& a, const auto& b) { return a.seconds < b.seconds; });
        }
        // An input script, even an empty one, means the keyboard drives instead of the demo walk.
        std::optional<ModernPlayInput> modern;
        if (!options.held.empty() || options.input_script) {
            input.emplace(load_native_input(options, 0));
            sim.set_control_record(&input->record());
            for (const auto& control : options.held)
                if (!input->hold(control)) throw std::runtime_error("unknown keyboard control: " + control);
            if (modern_controls) {
                modern.emplace(options.controls, *input, keymap);
                if (options.controls.weapon_groups_by_type) modern->default_groups(sim);
            }
        }
        if (options.night_vision) sim.dispatch_command(CommandId::Infrared);
        // Cockpit display state machines (FUN_100030b0) advance once per rendered frame:
        // render a frame before each command and after the ticks so requests take effect.
        for (const auto command : options.commands) {
            render_sim_frame(renderer.get(), options.width, options.height, texture);
            sim.dispatch_command(command);
        }
        if (loopback) {
            for (const char c : options.typed) loopback->frame(sim, static_cast<std::uint8_t>(c));
            if (options.send) loopback->frame(sim, '\r');
        }
        // Native key codes (DAT_1008de64) for the in-game menu, one per frame (FUN_10063020).
        for (const auto key : options.keys) {
            render_sim_frame(renderer.get(), options.width, options.height, texture);
            (void)native_menu_key(sim.native_overlays(), key);
        }
        // --audio-wav: one step of 11025 Hz stereo per tick, carrying the fractional frame.
        std::vector<std::uint8_t> recording;
        double frame_carry = 0.0;
        // Samples started per channel and reported: a chained sample (FUN_10031210) reuses its
        // channel and start tick, an emitter's file sample restarts on its channel.
        std::vector<std::uint32_t> reported_starts;
        std::size_t started = 0;
        auto record_audio = [&](int tick) {
            sim.present_native_audio();
            frame_carry += static_cast<double>(step) * kNativeSoundRate;
            const auto frames = static_cast<std::size_t>(frame_carry);
            frame_carry -= static_cast<double>(frames);
            std::vector<std::uint8_t> chunk(frames * 2, 128);
            sound.mix(chunk);
            if (!options.audio_wav) return;
            recording.insert(recording.end(), chunk.begin(), chunk.end());
            const auto channels = sound.channels();
            for (std::size_t c = 0; c < channels.size(); ++c) {
                const auto& ch = channels[c];
                if (!ch.playing) continue;
                if (reported_starts.size() < channels.size()) reported_starts.resize(channels.size());
                if (reported_starts[c] == ch.starts) continue;
                reported_starts[c] = ch.starts;
                ++started;
                // The WAIL32 arguments the original's shim log records (MW2_CIF_SOUND): the
                // Miles volume and pan, the playback rate and the priority word.
                std::cout << "tick " << tick << ": channel " << c << " sound 0x" << std::hex << ch.sound
                          << std::dec << ' ' << sound.sound_name(ch.sound) << (ch.voice ? " voice" : "")
                          << " vol=" << ch.miles_volume << " pan=" << ch.miles_pan << " rate=" << ch.rate
                          << " pri=0x" << std::hex << ch.priority << std::dec << '\n';
            }
        };
        std::size_t reported_events = 0;
        bool player_dead_reported = false;
        bool navs_reported = false;
        std::size_t reported_chunks = 0;
        std::int32_t reported_autopilot = 0;
        std::size_t next_event = 0;
        std::vector<std::pair<ScriptEvent, float>> releases; // {key, script seconds} for taps
        float next_modern_report = 0.0f;
        int next_shot = 0;
        std::unordered_map<std::int32_t, float> structure_hit_points; // Each structure's first reading.
        if (options.shot_dir) std::filesystem::create_directories(*options.shot_dir);
        const auto shoot = [&](int t) {
            char name[32];
            std::snprintf(name, sizeof name, "port%03d.bmp", next_shot);
            if (SDL_SaveBMP(surface.get(), (*options.shot_dir / name).string().c_str()) != 0) sdl_error("Save shot");
            const auto& st = sim.state();
            // The HUD's readout (FUN_10018830), from the velocity it reads at mover +0xf4.
            const int kph = native_speed_readout({st.ground_velocity.x / kMovementTicksPerSecond,
                st.vertical_velocity / kMovementTicksPerSecond, st.ground_velocity.z / kMovementTicksPerSecond},
                st.current_speed < 0.0f);
            std::uint32_t target = 0;
            if (sim.native_ai_bound() && sim.native_ai().player >= 0)
                target = sim.native_ai().movers[static_cast<std::size_t>(sim.native_ai().player)].current;
            // Destructible structures that have taken damage: object ID and hit points left.
            std::string damaged;
            for (const auto& obs : sim.building_collider().obstacles())
                if (obs.destructible && structure_hit_points.try_emplace(obs.object_id, obs.hit_points).first->second != obs.hit_points)
                    damaged += " " + std::to_string(obs.object_id) + ":" + std::to_string(static_cast<int>(obs.hit_points));
            // MW2_TRACE_OBJECTS="id,id,...": those objects' task positions (moving cars, doors).
            if (static const char* ids = std::getenv("MW2_TRACE_OBJECTS"); ids) {
                std::string line = "objects t=" + std::to_string(t * static_cast<double>(step));
                for (const char* p = ids; *p;) {
                    char* end = nullptr;
                    const long id = std::strtol(p, &end, 10);
                    if (end == p) { ++p; continue; }
                    p = end;
                    for (const auto& o : sim.task_runner().object_states())
                        if (o.object_id == id) {
                            char buf[80];
                            std::snprintf(buf, sizeof buf, " %ld:(%.0f,%.0f,%.0f)", id, o.position.x, o.position.y, o.position.z);
                            line += buf;
                        }
                    // The object's shape on the ray list (FUN_10010940), where the hit tests see it.
                    for (const auto& o : sim.native_static_obstacles())
                        if (o.object_id == id) {
                            char buf[80];
                            std::snprintf(buf, sizeof buf, " %ld@(%.0f,%.0f,%.0f)", id, o.center.x, o.center.y, o.center.z);
                            line += buf;
                        }
                }
                std::printf("%s\n", line.c_str());
            }
            // MW2_TRACE_LEVELS="x,z,r": kind-2/7 obstacles centred within r of (x, z) with their
            // current level and whether it was drawn (w) or is still local (l), as the shim's nodes=.
            if (static const char* spec = std::getenv("MW2_TRACE_LEVELS"); spec) {
                float x = 0, z = 0, r = 0;
                if (std::sscanf(spec, "%f,%f,%f", &x, &z, &r) == 3) {
                    std::string line = "levels t=" + std::to_string(t * static_cast<double>(step)) + " ";
                    for (const auto& o : sim.native_static_obstacles()) {
                        if (o.level_polygons.empty()) continue;
                        const float dx = o.center.x - x, dz = o.center.z - z;
                        if (dx * dx + dz * dz > r * r) continue;
                        char buf[96];
                        std::snprintf(buf, sizeof buf, "%d@%.0f,%.0f,%.0f/%.0fL%zu%s;", static_cast<int>(o.native_type), o.center.x,
                            o.center.y, o.center.z, o.radius, o.level, o.level_drawn[o.level] ? "w" : "l");
                        line += buf;
                    }
                    std::printf("%s\n", line.c_str());
                }
            }
            // MW2_TRACE_OBSTACLES="x,z,r": every static obstacle centred within r of (x, z): kind,
            // shape, centre, radius, box, flags, polygon and terrain-node counts.
            if (static const char* spec = std::getenv("MW2_TRACE_OBSTACLES"); spec) {
                float x = 0, z = 0, r = 0;
                if (std::sscanf(spec, "%f,%f,%f", &x, &z, &r) == 3) {
                    std::string line = "obstacles t=" + std::to_string(t * static_cast<double>(step)) + " ";
                    for (const auto& o : sim.native_static_obstacles()) {
                        const float dx = o.center.x - x, dz = o.center.z - z;
                        if (dx * dx + dz * dz > r * r) continue;
                        char buf[200];
                        std::snprintf(buf, sizeof buf, "%d:k%d s%d c=%.0f,%.0f,%.0f r=%.0f box=%.0f,%.0f,%.0f/%.0f,%.0f,%.0f f=%x poly=%zu tn=%zu dis=%d;",
                            o.object_id, static_cast<int>(o.native_type), static_cast<int>(o.shape), o.center.x, o.center.y, o.center.z,
                            o.radius, o.minimum.x, o.minimum.y, o.minimum.z, o.maximum.x, o.maximum.y, o.maximum.z, o.flags,
                            o.polygons.size(), o.terrain_nodes.size(), o.disabled ? 1 : 0);
                        line += buf;
                    }
                    std::printf("%s\n", line.c_str());
                }
            }
            // MW2_TRACE_RAY="x0,y0,z0,x1,y1,z1": that ray against the static obstacles (FUN_10010940,
            // no mover parts) each shot; MW2_TRACE_POLYS=id once dumps the obstacle's polygons and
            // terrain nodes.
            if (static const char* spec = std::getenv("MW2_TRACE_RAY"); spec) {
                float a[6]{};
                if (std::sscanf(spec, "%f,%f,%f,%f,%f,%f", &a[0], &a[1], &a[2], &a[3], &a[4], &a[5]) == 6) {
                    const auto hit = native_world_ray({a[0], a[1], a[2]}, {a[3], a[4], a[5]}, sim.native_static_obstacles(), -1);
                    std::printf("ray t=%.2f hit=%d obj=%d dist=%.1f n=%.3f,%.3f,%.3f\n", t * static_cast<double>(step), hit.hit ? 1 : 0,
                        hit.object ? hit.object->object_id : -1, hit.distance, hit.normal.x, hit.normal.y, hit.normal.z);
                }
                static bool dumped = false;
                if (const char* id = std::getenv("MW2_TRACE_POLYS"); id && !dumped) {
                    dumped = true;
                    for (const auto& o : sim.native_static_obstacles())
                        if (o.object_id == std::atoi(id)) {
                            for (const auto& poly : o.polygons) {
                                std::printf("poly n=%.3f,%.3f,%.3f", poly.normal.x, poly.normal.y, poly.normal.z);
                                for (const auto& v : poly.vertices) std::printf(" %.0f,%.0f,%.0f", v.x, v.y, v.z);
                                std::printf("\n");
                            }
                            for (const auto& node : o.terrain_nodes) {
                                std::printf("tnode %.0f,%.0f,%.0f/%.0f,%.0f,%.0f ch=%d,%d,%d,%d polys=", node.minimum.x, node.minimum.y,
                                    node.minimum.z, node.maximum.x, node.maximum.y, node.maximum.z, node.children[0], node.children[1],
                                    node.children[2], node.children[3]);
                                for (auto k : node.polygons) std::printf("%zu,", k);
                                std::printf("\n");
                            }
                        }
                }
            }
            // MW2_TRACE_NODES="x,z,r": mover part spheres centred within r of (x, z), in the
            // shim's MW2_CIF_PROBE_NODES layout (owner, centre, radius).
            if (static const char* nodes = std::getenv("MW2_TRACE_NODES"); nodes) {
                float x = 0, z = 0, r = 0;
                if (std::sscanf(nodes, "%f,%f,%f", &x, &z, &r) == 3) {
                    std::string line = "nodes t=" + std::to_string(t * static_cast<double>(step)) + " ";
                    for (const auto& part : sim.native_mover_parts()) {
                        const float dx = part.center.x - x, dz = part.center.z - z;
                        if (dx * dx + dz * dz > r * r) continue;
                        char buf[96];
                        std::snprintf(buf, sizeof buf, "%d@%.0f,%.0f,%.0f/%.0f;", part.owner, part.center.x, part.center.y,
                            part.center.z, part.radius);
                        line += buf;
                    }
                    std::printf("%s\n", line.c_str());
                }
            }
            std::printf("telemetry t=%.2f pos=(%.0f,%.0f,%.0f) heading=%.1f twist=%.1f kph=%d heat=%.1f power=%d target=0x%x chunks=%zu pitch=%.1f aimy=%.0f pick=0x%x gt=[%s]\n",
                t * static_cast<double>(step), st.pos_x, st.pos_y, st.pos_z, st.heading_deg, st.torso_twist_deg,
                kph, st.current_heat, static_cast<int>(st.power_phase), target,
                sim.active_chunks(), st.torso_pitch_deg, sim.player_aim_origin() ? sim.player_aim_origin()->y : 0.0f, sim.reticle_hit() ? sim.reticle_pick() : 0u, damaged.empty() ? "" : damaged.c_str() + 1);
            if (sim.native_ai_bound()) {
                // One record per mover, in the layout the ATI3DCIF shim's MW2_CIF_PROBE logs for
                // the original: team, kind, +0x14 flags, AI state, target, maneuver, power state,
                // heat, position and heading.
                const auto& world = sim.native_ai();
                const auto& units = sim.ai_manager().units();
                std::vector<int> mover_unit(world.movers.size(), -1);
                for (std::size_t u = 0; u < units.size(); ++u) {
                    const auto id = sim.npc_mover_id(u);
                    if (id >= 0 && static_cast<std::size_t>(id) < mover_unit.size()) mover_unit[static_cast<std::size_t>(id)] = static_cast<int>(u);
                }
                if (!navs_reported) { // The nav table once, as the probe's "probe navs" line.
                    navs_reported = true;
                    std::string navs = "navs";
                    for (std::size_t k = 0; k < world.navs.size(); ++k) {
                        const auto& nav = world.navs[k];
                        char buf[64];
                        std::snprintf(buf, sizeof buf, " %zu:%d,%d/%x/%d", k, static_cast<int>(nav.position.x),
                            static_cast<int>(nav.position.z), nav.flags, static_cast<int>(nav.radius));
                        navs += buf;
                    }
                    std::printf("%s\n", navs.c_str());
                    // The player team's order targets (index | category << 8), once.
                    if (const auto* team = sim.native_orders().team(sim.native_orders().player_team())) {
                        std::string targets = "targets";
                        for (std::size_t k = 0; k < team->orders.size(); ++k) {
                            if (team->orders[k].targets.empty()) continue;
                            targets += " " + std::to_string(k) + ":";
                            char buf[16];
                            for (std::size_t j = 0; j < team->orders[k].targets.size(); ++j) {
                                std::snprintf(buf, sizeof buf, "%s%x", j ? "," : "", team->orders[k].targets[j]);
                                targets += buf;
                            }
                        }
                        std::printf("%s\n", targets.c_str());
                    }
                    // MW2_TRACE_AI_OBJECTS: the GT records the AI targets as 0x400 | index, once,
                    // and each NPC unit's MEK and weapon records.
                    if (std::getenv("MW2_TRACE_AI_OBJECTS"))
                        for (std::size_t k = 0; k < sim.ai_manager().units().size(); ++k) {
                            const auto& u = sim.ai_manager().units()[k];
                            std::printf("aiunit %zu mek=%s weapons=%zu\n", k, u.spawn_record.config_str.c_str(), u.loadout.weapons.size());
                        }
                    if (std::getenv("MW2_TRACE_AI_OBJECTS"))
                        for (std::size_t k = 0; k < world.objects.size() && k < world_scene.ground_targets.size(); ++k) {
                            const auto& o = world.objects[k];
                            const auto& gt = world_scene.ground_targets[k];
                            const auto object = std::find_if(world_scene.objects.begin(), world_scene.objects.end(),
                                [&](const auto& so) { return so.id == gt.intact_object_id; });
                            std::string levels;
                            for (const auto& obstacle : sim.native_static_obstacles())
                                if (obstacle.object_id == gt.intact_object_id) {
                                    levels = " levels=" + std::to_string(obstacle.level_polygons.size()) + "@" + std::to_string(obstacle.level);
                                    for (const auto& faces : obstacle.level_polygons) levels += "," + std::to_string(faces.size());
                                }
                            if (object != world_scene.objects.end())
                                for (const auto& mesh : object->meshes) levels += " " + mesh.name + "/" + std::to_string(mesh.flags);
                            std::printf("aiobject %zx %s obj=%d hp=%d pos=(%.0f,%.0f,%.0f) r=%.0f flags=%x team=%d ray=%d type=%d meshes=%zu hidden=%d parent=%d%s%s\n", k,
                                gt.name.c_str(), gt.intact_object_id, gt.hit_points, o.position.x, o.position.y, o.position.z,
                                o.radius, o.flags, o.team, o.ray_node ? 1 : 0, object != world_scene.objects.end() ? object->type : -1,
                                object != world_scene.objects.end() ? object->meshes.size() : 0,
                                object != world_scene.objects.end() && object->hidden ? 1 : 0,
                                object != world_scene.objects.end() ? object->parent_id : -1, o.destroyed ? " destroyed" : "", levels.c_str());
                        }
                }
                std::string line = "movers t=" + std::to_string(t * static_cast<double>(step)) + " hits_taken=" +
                    std::to_string(sim.mission_stats().player_hits_taken) + " rng=" + std::to_string(sim.random_cursor()) +
                    " player_shots=" + std::to_string(sim.mission_stats().player_shots);
                {   // Mission end as the shim's probe logs it: DAT_10184848 and the player team's +0x38.
                    const auto* team = sim.native_orders().team(sim.native_orders().player_team());
                    line += " over=" + std::to_string(sim.net_flow().mission_over ? 1 : 0) + " st=" +
                        std::to_string(team ? static_cast<int>(team->mission_status) : -1);
                    // FUN_1000b1e0's order runtime as the probe logs it: per team the current
                    // order, then each order's status as one hex digit.
                    line += " ord=";
                    const auto& teams = sim.native_orders().teams();
                    for (std::size_t k = 0; k < teams.size() && k < 8; ++k) {
                        line += (k ? "," : "") + std::to_string(teams[k].current) + ":";
                        for (const auto& order : teams[k].orders)
                            line += order.status < 16 ? "0123456789abcdef"[order.status] : 'x';
                    }
                }
                for (const auto& m : world.movers) {
                    const auto unit = m.id >= 0 && static_cast<std::size_t>(m.id) < mover_unit.size() ? mover_unit[static_cast<std::size_t>(m.id)] : -1;
                    const int power = m.id == world.player ? static_cast<int>(st.power_phase)
                        : unit >= 0 ? units[static_cast<std::size_t>(unit)].damage.power_state : -99;
                    const float heat = m.id == world.player ? st.current_heat : m.heat;
                    // The probe's f: mover +0x14, the GPS sensor bits with the state bits.
                    const unsigned flags = m.sensor_flags | (m.hidden ? 2u : 0u) | (m.destroyed ? 4u : 0u) | (m.flag10 ? 0x10u : 0u) | (m.designated ? 0x20u : 0u);
                    char buf[200];
                    std::snprintf(buf, sizeof buf, " |%d:t%d k%d f%x s%d tg%x mv%d pw%d ht%d p%d,%d,%d h%d th%d rd%d b%d", m.id, m.team, m.kind,
                        flags, static_cast<int>(static_cast<std::int16_t>(m.state)), m.target, m.maneuver, power,
                        static_cast<int>(heat), static_cast<int>(m.position.x), static_cast<int>(m.position.y),
                        static_cast<int>(m.position.z), static_cast<int>(m.heading_deg),
                        static_cast<int>(m.controls.throttle * 10000.0f), static_cast<int>(m.controls.rudder), m.blocked ? 1 : 0);
                    line += buf;
                    if (unit >= 0) { // Scalar speed (x1000) and the ground normal's horizontal parts (x1000).
                        const auto& u = units[static_cast<std::size_t>(unit)];
                        std::snprintf(buf, sizeof buf, " cs%g gn%d,%d", static_cast<double>(u.current_speed / kMovementTicksPerSecond),
                            static_cast<int>(u.ground_normal.x * 1000.0f), static_cast<int>(u.ground_normal.z * 1000.0f));
                        line += buf;
                    }
                    // As the shim's ai=: flags +0x152, hostile +0x154, event +0x144, AIT state counts.
                    std::snprintf(buf, sizeof buf, " ai=%x/%d/%x", m.flags152, m.hostile_to_player, m.event_code);
                    line += buf;
                    for (std::size_t k = 0; k < m.ait.size(); ++k) {
                        std::size_t states = 0;
                        for (const auto& table : world.ait_tables)
                            if (m.ait[k] > 0 && table.id == m.ait[k]) states = table.states.size();
                        line += (k ? "." : "/") + std::to_string(states);
                    }
                    if (unit >= 0 && static_cast<std::size_t>(unit) < sim.npc_weapon_slots().size()) {
                        // As the shim's wn=: the slots FUN_10020b50 sees, state (-1 dead) / rounds.
                        const auto& slots = sim.npc_weapon_slots()[static_cast<std::size_t>(unit)];
                        line += " wn=" + std::to_string(slots.size());
                        for (std::size_t w = 0; w < slots.size(); ++w)
                            line += (w ? "," : ":") + std::to_string(slots[w].enabled ? 0 : -1) + "/" + std::to_string(slots[w].ammo_rounds);
                    }
                }
                {   // Team alliances (FUN_10019400: team table +0x0c) and the player's team.
                    std::string teams = " pteam=" + std::to_string(sim.native_orders().player_team()) + " tal=";
                    for (std::size_t k = 0; k < world.teams.size(); ++k)
                        teams += (k ? "," : "") + std::to_string(world.teams[k].alliance);
                    line += teams;
                }
                // Claimed navpoints (flag 1: formation and own navs) as the shim logs them.
                for (std::size_t n = 0; n < world.navs.size(); ++n) {
                    const auto& nav = world.navs[n];
                    if (!(nav.flags & 1)) continue;
                    char buf[96];
                    std::snprintf(buf, sizeof buf, " nav%zu:o%x f%x p%d,%d,%d r%d", n, nav.owner, nav.flags,
                        static_cast<int>(nav.position.x), static_cast<int>(nav.position.y), static_cast<int>(nav.position.z),
                        static_cast<int>(nav.radius));
                    line += buf;
                }
                // The player's target code as the shim logs it (mover +0xdc).
                if (world.player >= 0 && static_cast<std::size_t>(world.player) < world.movers.size()) {
                    const auto target = world.movers[static_cast<std::size_t>(world.player)].current;
                    char tgt[80];
                    std::snprintf(tgt, sizeof tgt, " tgt=0x%x", target);
                    line += tgt;
                    if ((target & 0xf00) == 0x100 && (target & 0xff) < world.navs.size()) { // The nav it heads for.
                        const auto& nav = world.navs[target & 0xff];
                        std::snprintf(tgt, sizeof tgt, " tnav=%d,%d", static_cast<int>(nav.position.x), static_cast<int>(nav.position.z));
                        line += tgt;
                    }
                }
                // The player's weapon records as the shim logs them: catalog/state/group/ammo.
                line += " wp sel=" + std::to_string(sim.player_weapon_state().selected);
                for (const auto& slot : sim.player_weapon_slots()) {
                    if (!slot.weapon) break;
                    int phase = !slot.enabled ? -1 : slot.cycle.phase == NativeWeaponCycle::Phase::Ready ? 1
                        : slot.cycle.phase == NativeWeaponCycle::Phase::Streaming ? 2
                        : slot.cycle.phase == NativeWeaponCycle::Phase::Repeat ? 3 : 0;
                    char buf[64];
                    std::snprintf(buf, sizeof buf, " %d/%d/%d/%d", static_cast<int>(slot.weapon - get_standard_weapon_catalog().data()), phase,
                        slot.group, slot.ammo_rounds);
                    line += buf;
                }
                // The player's zones as the shim logs them: front/rear/structure per zone.
                line += " zn";
                for (const auto& zone : sim.damage_state().zones) {
                    char buf[48];
                    std::snprintf(buf, sizeof buf, " %d/%d/%d", static_cast<int>(zone.front_armor),
                        static_cast<int>(zone.rear_armor), static_cast<int>(zone.internal_structure));
                    line += buf;
                }
                std::printf("%s\n", line.c_str());
            }
            ++next_shot;
        };
        // Held CTRL / ALT / SHIFT go into each key word, as SDL's modifier state does in the
        // interactive loop (cheat codes need all three, FUN_10035940).
        Uint16 held_mod = 0;
        const auto modifier = [](SDL_Scancode code) -> Uint16 {
            switch (code) {
            case SDL_SCANCODE_LCTRL: return KMOD_LCTRL;
            case SDL_SCANCODE_RCTRL: return KMOD_RCTRL;
            case SDL_SCANCODE_LALT: return KMOD_LALT;
            case SDL_SCANCODE_RALT: return KMOD_RALT;
            case SDL_SCANCODE_LSHIFT: return KMOD_LSHIFT;
            case SDL_SCANCODE_RSHIFT: return KMOD_RSHIFT;
            default: return 0;
            }
        };
        for (int t = 0; t < max_ticks; ++t) {
            if (sim.native_paused()) break; // FUN_10009f10: the menu pauses the timer.
            update_listener();
            if (input) {
                if (modern) (void)modern->update_passthrough(sim);
                // A key or mouse button through the modern controls, else the native keyboard.
                const auto press = [&](const ScriptEvent& e, bool down) {
                    if (modern && e.mouse) {
                        modern->button(static_cast<Uint8>(e.mouse - 0x200), down);
                    } else if (modern) {
                        modern->key(e.key, down, sim.native_overlays());
                    } else {
                        const auto key = *pc_key(e.key);
                        if (down) {
                            input->key_down(key.scancode, key.extended);
                            held_mod = static_cast<Uint16>(held_mod | modifier(e.key));
                        } else {
                            held_mod = static_cast<Uint16>(held_mod & ~modifier(e.key));
                            input->key_up(key.scancode, key.extended, native_key_word(key, held_mod));
                        }
                    }
                };
                for (auto it = releases.begin(); it != releases.end();) {
                    if (it->second > static_cast<float>(t) * step + 1e-4f) { ++it; continue; }
                    press(it->first, false);
                    it = releases.erase(it);
                }
                for (; next_event < script.size() && script[next_event].seconds <= static_cast<float>(t) * step + 1e-4f; ++next_event) {
                    const auto& e = script[next_event];
                    static constexpr const char* kNames[] = {"down ", "up ", "tap ", "move ", "wheel "};
                    std::cout << "tick " << t << ": " << kNames[e.action] << e.name;
                    if (e.action == 3) std::cout << ' ' << e.dy;
                    std::cout << '\n';
                    if (e.action == 3) { modern->motion(e.dx, e.dy); continue; }
                    if (e.action == 4) { modern->wheel(static_cast<int>(e.dx)); continue; }
                    press(e, e.action != 1);
                    // Held 0.1 s, as run_original_script.py holds a tap on the original.
                    if (e.action == 2) releases.emplace_back(e, e.seconds + 0.1f);
                }
            }
            bool framed = false;
            // MW2_STEP_JITTER=<ticks>: each update's length moves by the change in a uniform
            // offset in [-ticks, ticks] (seed MW2_STEP_SEED), so updates vary as the original's
            // frames do (0 to 5 ticks) while the clock stays within the offset of t * step.
            float frame_step = game_step;
            if (static const float jitter = std::getenv("MW2_STEP_JITTER") ? std::stof(std::getenv("MW2_STEP_JITTER")) : 0.0f;
                jitter > 0.0f) {
                static std::uint32_t seed = std::getenv("MW2_STEP_SEED") ? static_cast<std::uint32_t>(std::stoul(std::getenv("MW2_STEP_SEED"))) : 1u;
                static float previous = 0.0f;
                seed = seed * 1664525u + 1013904223u;
                const float offset = (static_cast<float>(seed >> 8) / 16777216.0f * 2.0f - 1.0f) * jitter;
                frame_step = std::max(0.0f, game_step + (offset - previous) / kMovementTicksPerSecond);
                previous = offset;
            }
            if (input) { // FUN_10038c60 before the update, as in the interactive loop.
                if (modern) modern->before_poll(sim);
                input->poll(sim.pending_elapsed_ticks(frame_step), sim.native_overlays().input_enabled);
                if (modern) modern->after_poll(sim, step);
                // The polled key word goes to the menu, else through GAMEKEY.MAP to FUN_100360a0.
                auto [word, command] = modern ? modern->next_key()
                    : std::pair<std::uint16_t, CommandId>{input->key_word(), CommandId::Unknown};
                if (!modern && word != 0) command = keymap.lookup_keycode(word);
                if (word != 0 && native_menu_key(sim.native_overlays(), word)) {
                    word = 0;
                    command = CommandId::Unknown;
                }
                if (!loopback) {
                    (void)sim.native_frame(word, command);
                    framed = true;
                }
                for (const auto command : input->record_commands()) sim.dispatch_command(command);
                controls = input->controls();
            }
            sim.step(frame_step, controls);
            if (loopback) loopback->frame(sim);
            else if (!framed) (void)sim.native_frame(0, CommandId::Unknown); // FUN_100360a0 every pass.
            if (modern && static_cast<float>(t) * step >= next_modern_report - 1e-4f) {
                print_modern_report(static_cast<double>(t) * step, *input, sim);
                next_modern_report += 0.5f;
            }
            advance_palette();
            controls.fire_primary = false;
            record_audio(t); // AIL mixes in real time whether or not it is recorded.
            // Mission progress for scripted runs: each order and mission result once.
            {
                const auto& events = sim.native_orders().events();
                static constexpr const char* kinds[] = {"order succeeded", "order failed", "mission succeeded",
                                                        "mission failed", "mission time exceeded"};
                for (; reported_events < events.size(); ++reported_events) {
                    const auto& event = events[reported_events];
                    std::cout << "tick " << t << ": team " << event.team << ' '
                              << kinds[static_cast<std::size_t>(event.kind)];
                    if (event.order >= 0) std::cout << " order " << event.order;
                    std::cout << '\n';
                }
                if (const auto chunks = sim.active_chunks(); chunks > reported_chunks)
                    std::cout << "tick " << t << ": part detached (" << chunks << " lying)\n";
                reported_chunks = sim.active_chunks();
                if (sim.autopilot() != reported_autopilot) {
                    reported_autopilot = sim.autopilot();
                    std::cout << "tick " << t << ": autopilot " << (reported_autopilot ? "on" : "off") << '\n';
                }
                if (!player_dead_reported && sim.player_health().is_destroyed()) {
                    std::cout << "tick " << t << ": player destroyed\n";
                    player_dead_reported = true;
                }
            }
            if (sim.net_flow().exit || sim.exit_requested()) {
                std::cout << "exit at tick " << t << (sim.net_flow().mission_over ? " (mission over)" : "");
                // The player team's +0x38: 2 success, 3 failure, 4 time exceeded.
                if (const auto* team = sim.native_orders().team(sim.native_orders().player_team())) {
                    static constexpr const char* results[] = {"", "", " success", " failure", " time exceeded"};
                    if (team->mission_status < 5) std::cout << results[team->mission_status];
                }
                std::cout << '\n';
                break;
            }
            // SimMain draws a frame per update; the camera filters (FUN_1002cde0) advance per
            // frame, so command runs render each tick for the views to settle. Comparison runs
            // (--shot-dir) render every update too, since frame-driven state (LOD, displays)
            // feeds back into the simulation.
            if (!options.commands.empty() || !options.keys.empty() || options.shot_dir)
                render_sim_frame(renderer.get(), options.width, options.height, texture);
            (void)sim.take_image_dump(); // Without a frame DUMP_GIF only shows its bar.
            sim.native_overlays().live_calls.clear(); // No music to pause headless.
            // Shot t is the frame drawn after update t, as the original's first frame follows
            // its first update (its HUD never sees the power state 0 of the first update).
            if (options.shot_dir && static_cast<float>(t) * step >= next_shot * options.shot_interval - 1e-4f) shoot(t);
        }
        write_mission_results();
        // Headless native mix of whatever the steps requested (8-bit stereo, 11025 Hz).
        std::vector<std::uint8_t> audio_buf(1024, 128);
        sound.mix(audio_buf);
        if (options.audio_wav) {
            std::ofstream wav(*options.audio_wav, std::ios::binary);
            if (!wav) throw std::runtime_error("cannot write " + options.audio_wav->string());
            auto u32 = [&](std::uint32_t v) { for (int b = 0; b < 4; ++b) wav.put(static_cast<char>(v >> (8 * b))); };
            auto u16 = [&](std::uint16_t v) { wav.put(static_cast<char>(v)); wav.put(static_cast<char>(v >> 8)); };
            const auto bytes = static_cast<std::uint32_t>(recording.size());
            wav.write("RIFF", 4); u32(36 + bytes); wav.write("WAVEfmt ", 8); u32(16);
            u16(1); u16(2); u32(kNativeSoundRate); u32(kNativeSoundRate * 2); u16(2); u16(8);
            wav.write("data", 4); u32(bytes);
            wav.write(reinterpret_cast<const char*>(recording.data()), static_cast<std::streamsize>(bytes));
            std::size_t loud = 0;
            for (const auto v : recording) loud += v != 128;
            std::cout << "audio: " << recording.size() / 2 << " frames, " << loud << " non-silent bytes, "
                      << started << " samples started\n";
        }

        if (!options.commands.empty() || !options.keys.empty()) render_sim_frame(renderer.get(), options.width, options.height, texture);
        render_sim_frame(renderer.get(), options.width, options.height, texture);
        if (SDL_SaveBMP(surface.get(), options.screenshot->string().c_str()) != 0) sdl_error("Save screenshot");
        return 0;
    }

    if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) sdl_error("Initialize SDL video");
    struct VideoCleanup { ~VideoCleanup() { SDL_QuitSubSystem(SDL_INIT_VIDEO); } } video_cleanup;

    // Optional SDL2 audio: the WAIL32 waveOut format (FUN_10030d50: 11025 Hz, 8-bit stereo)
    // for effects and voice, and a second device for the MCI CD track (user-supplied WAVs).
    NativeCdAudio cd(options.game_directory ? *options.game_directory / "audio" : std::filesystem::path{});
    bool music_paused = false;
    NativeMusicPause music_pause; // DAT_10183a28
    SDL_AudioDeviceID audio_dev = 0, music_dev = 0;
    const bool audio = SDL_InitSubSystem(SDL_INIT_AUDIO) == 0;
    if (audio) {
        SDL_AudioSpec want{}, have{};
        want.freq = kNativeSoundRate;
        want.format = AUDIO_U8;
        want.channels = 2;
        want.samples = 512;
        want.userdata = &sound;
        want.callback = [](void* userdata, Uint8* stream, int len) {
            static_cast<NativeSoundRuntime*>(userdata)->mix(std::span<std::uint8_t>(stream, static_cast<std::size_t>(len)));
        };
        audio_dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
        if (audio_dev != 0) SDL_PauseAudioDevice(audio_dev, 0);
        // FUN_10030a20 at mission start (0x100097dc); skipped without a CD or a valid track.
        if (cd.play(music_track)) {
            SDL_AudioSpec music{}, got{};
            music.freq = NativeCdAudio::kRate;
            music.format = AUDIO_S16SYS;
            music.channels = 2;
            music.samples = 2048;
            music.userdata = &cd;
            music.callback = [](void* userdata, Uint8* stream, int len) {
                std::vector<std::int16_t> frames(static_cast<std::size_t>(len) / 2);
                static_cast<NativeCdAudio*>(userdata)->mix(frames);
                std::memcpy(stream, frames.data(), frames.size() * 2);
            };
            music_dev = SDL_OpenAudioDevice(nullptr, 0, &music, &got, 0);
            if (music_dev != 0) SDL_PauseAudioDevice(music_dev, 0);
        }
    }
    struct AudioCleanup {
        bool initialized;
        SDL_AudioDeviceID devices[2];
        ~AudioCleanup() {
            for (const auto dev : devices)
                if (dev != 0) SDL_CloseAudioDevice(dev);
            if (initialized) SDL_QuitSubSystem(SDL_INIT_AUDIO);
        }
    } audio_cleanup{audio, {audio_dev, music_dev}};
    // Without a WAIL32 device DAT_10183a70 stays zero: no samples, and messages use text.
    if (audio_dev == 0) {
        auto settings = sound.settings();
        settings.enabled = false;
        sound.set_settings(settings);
    }

    const std::string title = "MechWarrior 2 ATI Simulation | " + world_entry.filename + " | " + mek_entry.filename;
    SDL_SetWindowTitle(window.get(), title.c_str()); // Opened before the load (StartSupanim).

    Texture texture(nullptr, SDL_DestroyTexture);
    // Gamepads stand in for the joystick driver (FUN_10039250): one per joystickN device.
    std::vector<std::unique_ptr<SDL_GameController, decltype(&SDL_GameControllerClose)>> pads;
    const bool pad_system = SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) == 0;
    struct PadCleanup { bool on; ~PadCleanup() { if (on) SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER); } } pad_cleanup{pad_system};
    if (pad_system)
        for (int i = 0; i < SDL_NumJoysticks(); ++i)
            if (SDL_IsGameController(i))
                if (auto* pad = SDL_GameControllerOpen(i)) pads.emplace_back(pad, SDL_GameControllerClose);
    NativeInput input = load_native_input(options, static_cast<int>(pads.size()));
    sim.set_control_record(&input.record());
    std::optional<ModernPlayInput> modern;
    if (options.controls.scheme == ControlScheme::Modern) {
        modern.emplace(options.controls, input, keymap);
        if (options.controls.weapon_groups_by_type) modern->default_groups(sim);
    }
    bool mouse_captured = false;
    // Keys down as the menu turned the modern controls off: they acted on the press, so their
    // release queues no word for the original's controls (the menu would take it again).
    std::array<bool, SDL_NUM_SCANCODES> pressed_under_modern{};
    // The frame of a fullscreen window with a chosen resolution, scaled to the screen.
    std::optional<std::pair<int, int>> fullscreen_frame;
    if (options.fullscreen && options.fixed_size) fullscreen_frame = std::pair{options.width, options.height};
    // The menu's port rows as Accept sets them: the window follows at once, and the controls
    // change under the open menu, which owns the keyboard either way.
    const auto apply_port_settings = [&](const PortMenuSettings& next) {
        if (!(next.display == port_settings.display)) {
            SDL_SetWindowFullscreen(window.get(), next.display.fullscreen ? static_cast<Uint32>(SDL_WINDOW_FULLSCREEN_DESKTOP) : 0u);
            if (next.display.fullscreen) {
                fullscreen_frame = std::pair{next.display.width, next.display.height};
            } else {
                fullscreen_frame.reset();
                SDL_SetWindowResizable(window.get(), SDL_TRUE); // Opened fullscreen, it was not.
                SDL_SetWindowSize(window.get(), next.display.width, next.display.height);
                SDL_SetWindowPosition(window.get(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
            }
            if (options.settings_directory) save_display_settings(*options.settings_directory, next.display);
        }
        if (next.controls != port_settings.controls) {
            const bool modern_now = next.controls.scheme == ControlScheme::Modern;
            if (modern_now != modern.has_value()) {
                if (modern_now) {
                    SDL_SetWindowGrab(window.get(), SDL_FALSE);
                    // The cursor no longer feeds the mouse: its axes centre (the torso's resets
                    // would read them back otherwise) and its buttons let go.
                    input.mouse(1, 1, 2, 2, false, false, false, true);
                    input.mouse(0, 0, 1, 1, false, false, false, false);
                    modern.emplace(next.controls, input, keymap);
                } else {
                    modern.reset();
                    SDL_SetRelativeMouseMode(SDL_FALSE);
                    int count = 0;
                    const Uint8* keys = SDL_GetKeyboardState(&count);
                    for (int code = 0; code < std::min<int>(count, SDL_NUM_SCANCODES); ++code)
                        pressed_under_modern[static_cast<std::size_t>(code)] = keys[code] != 0;
                }
                mouse_captured = false;
            } else if (modern) {
                modern->set_options(next.controls);
            }
            // A new way to fire: the groups the modern controls start a mission with.
            if (modern && next.controls.weapon_groups_by_type &&
                (port_settings.controls.scheme != ControlScheme::Modern || !port_settings.controls.weapon_groups_by_type))
                modern->default_groups(sim);
            if (options.settings_directory && !options.controls_for_run)
                save_control_settings(*options.settings_directory / kControlSettingsFile, next.controls);
        }
        port_settings = next;
    };
    bool running = true;
    // SimMain's elapsed ticks (DAT_1017ef9c) come from the clock, not a fixed frame step: the
    // loop advances the simulation by the wall-clock time since the previous pass (the step
    // keeps the fractional remainder of the timer's 181.998 Hz), so rendering time no longer
    // slows the game.
    // A pass longer than half a second (a dragged window, a debugger) is clamped; the native
    // code itself faults on 542 or more elapsed ticks (FUN_10011c80's static).
    const double counter_rate = static_cast<double>(SDL_GetPerformanceFrequency());
    auto last_counter = SDL_GetPerformanceCounter();
    const auto loop_counter = last_counter;
    const auto loop_ticks = sim.simulation_ticks();
    auto final_pass_counter = last_counter;
    // The pacing's schedule: one pass every 1/60 s from the loop's start (see the end of a pass).
    const auto pass_period = static_cast<Uint64>(counter_rate / 60.0);
    auto pass_deadline = last_counter;
    long passes = 0, clamped = 0;
    double lost_seconds = 0.0;
    double busy_seconds = 0.0; // Pass time before the pacing sleep: what the frames cost.
    constexpr double kMaxPassSeconds = 0.5;
    while (running) {
        const auto pass_counter = SDL_GetPerformanceCounter();
        final_pass_counter = pass_counter;
        ++passes;
        const double raw_seconds = static_cast<double>(pass_counter - last_counter) / counter_rate;
        if (raw_seconds > kMaxPassSeconds) {
            ++clamped;
            lost_seconds += raw_seconds - kMaxPassSeconds;
        }
        const float frame_seconds = static_cast<float>(std::min(kMaxPassSeconds, raw_seconds));
        // Simulation seconds are 181 ticks; real time runs the timer's 181.998 (FUN_10008740).
        const float game_seconds = static_cast<float>(frame_seconds * kRealToGameSeconds);
        last_counter = pass_counter;
        const bool passthrough = modern && modern->update_passthrough(sim);
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) running = false;
            if (modern) { // The modern controls: keys, mouse buttons, the wheel and relative motion.
                if ((event.type == SDL_KEYDOWN || event.type == SDL_KEYUP) && event.key.repeat == 0)
                    modern->key(event.key.keysym.scancode, event.type == SDL_KEYDOWN, sim.native_overlays());
                else if (event.type == SDL_MOUSEBUTTONUP || (event.type == SDL_MOUSEBUTTONDOWN && mouse_captured))
                    modern->button(event.button.button, event.type == SDL_MOUSEBUTTONDOWN);
                else if (event.type == SDL_MOUSEWHEEL && mouse_captured)
                    modern->wheel(event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -event.wheel.y : event.wheel.y);
                else if (event.type == SDL_MOUSEMOTION && mouse_captured)
                    modern->motion(static_cast<float>(event.motion.xrel), static_cast<float>(event.motion.yrel));
                continue;
            }
            // FUN_10037050: key down sets the scancode bit; key up clears it and queues the word.
            if ((event.type == SDL_KEYDOWN || event.type == SDL_KEYUP) && event.key.repeat == 0) {
                const auto key = pc_key(event.key.keysym.scancode);
                if (!key) continue;
                if (event.type == SDL_KEYDOWN) input.key_down(key->scancode, key->extended);
                else input.key_up(key->scancode, key->extended,
                    std::exchange(pressed_under_modern[event.key.keysym.scancode], false) ? std::uint16_t{0}
                                                                                         : native_key_word(*key, event.key.keysym.mod));
            }
        }
        // Device polls (FUN_10034d50, FUN_10039a40) and FUN_10038c60.
        const bool active = (SDL_GetWindowFlags(window.get()) & SDL_WINDOW_INPUT_FOCUS) != 0;
        int window_w{}, window_h{}, mouse_x{}, mouse_y{};
        SDL_GetWindowSize(window.get(), &window_w, &window_h);
        if (modern) {
            // The modern controls capture the mouse while they drive (relative motion, hidden
            // cursor) and free it for the original's menu, a chat line and the prompts.
            const bool capture = active && !passthrough;
            if (capture != mouse_captured) {
                SDL_SetRelativeMouseMode(capture ? SDL_TRUE : SDL_FALSE);
                mouse_captured = capture;
                // A button held as the capture ends may never report its release.
                if (!capture)
                    for (Uint8 b = SDL_BUTTON_LEFT; b <= SDL_BUTTON_X2; ++b) modern->button(b, false);
            }
        } else {
            SDL_SetWindowGrab(window.get(), active ? SDL_TRUE : SDL_FALSE); // ClipCursor
            const auto buttons = SDL_GetMouseState(&mouse_x, &mouse_y);
            input.mouse(mouse_x, mouse_y, window_w, window_h, (buttons & SDL_BUTTON_LMASK) != 0,
                        (buttons & SDL_BUTTON_MMASK) != 0, (buttons & SDL_BUTTON_RMASK) != 0, active);
        }
        for (std::size_t p = 0; p < pads.size(); ++p) {
            auto* pad = pads[p].get();
            // SDL adaptation of the calibrated FUN_10039c10 (centre 0, dead zone 4096).
            auto axis = [&](SDL_GameControllerAxis a) {
                return native_joystick_axis(SDL_GameControllerGetAxis(pad, a), 4096, 0, 65536.0 / (32767 - 4096));
            };
            const std::array<std::int32_t, 6> axes{axis(SDL_CONTROLLER_AXIS_LEFTY), axis(SDL_CONTROLLER_AXIS_LEFTX),
                axis(SDL_CONTROLLER_AXIS_RIGHTY), axis(SDL_CONTROLLER_AXIS_RIGHTX),
                axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT), axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT)};
            std::uint32_t mask = 0;
            for (int b = 0; b < SDL_CONTROLLER_BUTTON_DPAD_UP; ++b)
                if (SDL_GameControllerGetButton(pad, static_cast<SDL_GameControllerButton>(b))) mask |= 1u << b;
            // dwPOV: only an exact cardinal direction sets a hat bit.
            const bool up = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_UP);
            const bool right = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
            const bool down = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
            const bool left = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
            const int hat = up + right + down + left != 1 ? -1 : up ? 0 : right ? 1 : down ? 2 : 3;
            input.joystick(static_cast<int>(p), axes, active ? mask : 0u, active ? hat : -1);
        }
        const bool typing = sim.native_hud().communication != 0; // DAT_10180388
        if (modern) modern->before_poll(sim);
        input.poll(sim.pending_elapsed_ticks(game_seconds), sim.native_overlays().input_enabled, typing);
        if (modern) modern->after_poll(sim, frame_seconds);
        for (const auto& [device, axis] : input.take_recentres()) { // FUN_10034cd0
            if (modern || input.devices()[static_cast<std::size_t>(device)].kind != NativeInputDeviceKind::Mouse) continue;
            SDL_GetMouseState(&mouse_x, &mouse_y);
            SDL_WarpMouseInWindow(window.get(), axis == 1 ? window_w / 2 : mouse_x, axis == 0 ? window_h / 2 : mouse_y);
        }
        // The polled key word (DAT_1008de64) goes to the menu (FUN_10063020, which clears it
        // when consumed) unless the message prompt owns the keyboard, then every frame to
        // FUN_100360a0: death and mission-over prompts, the exit timer and GAMEKEY.MAP
        // (FUN_10038fa0 -> FUN_10036440, which writes the control record). The modern controls
        // queue the word with the command they resolved instead.
        auto [word, command] = modern ? modern->next_key()
            : std::pair<std::uint16_t, CommandId>{input.key_word(), CommandId::Unknown};
        if (!modern && word != 0) command = keymap.lookup_keycode(word);
        if (word != 0 && !typing && native_menu_key(sim.native_overlays(), word)) {
            word = 0;
            command = CommandId::Unknown;
        }
        if (loopback) loopback->frame(sim, word, command);
        else (void)sim.native_frame(word, command);
        for (const auto command : input.record_commands()) sim.dispatch_command(command);
        const AnalogControlState controls = input.controls();
        if (sim.exit_requested()) running = false; // FLEE TO WINDOWS (DAT_10195ae0).
        if (sim.net_flow().exit) running = false;  // DAT_1017f098: CTRL-Q or the exit timer.
        if (!sim.native_paused()) { // FUN_10009f10: the in-game menu pauses the timer.
            sim.step(game_seconds, controls);
            advance_palette();
        }
        if (loopback) {
            loopback->frame(sim);
            if (sim.net_flow().exit) running = false;
        }
        // FUN_10009f10: pausing (PAUSE_GAME or the menu) pauses the track (FUN_10030d20 ->
        // FUN_10030af0) and unpausing resumes it (FUN_10030d40 -> FUN_10030b40).
        // FUN_10030d20 also ends every effect sample (FUN_10031a70(0)), drops the queued voice
        // messages and stops the voice (FUN_10030550); FUN_10030d40 resumes the voice at the
        // voice volume (FUN_10030580).
        if (sim.native_paused() != music_paused) {
            music_paused = sim.native_paused();
            if (music_paused) {
                if (music_pause.pause()) cd.pause();
                sound.stop_all(false);
                sim.drop_queued_messages();
                sound.pause_voice();
            } else {
                if (music_pause.resume()) cd.resume();
                sound.resume_voice(sim.native_overlays().engine[static_cast<std::size_t>(NativeMenuSetting::Voice)]);
            }
        }
        // FUN_10030750 per live call of a selected sound slider: effects and voice pause the
        // music (FUN_10030af0), music resumes it (FUN_10030b40) so its volume can be heard.
        for (const auto setting : sim.native_overlays().live_calls) {
            if (setting == NativeMenuSetting::Music) {
                if (music_pause.resume()) cd.resume();
            } else if (setting == NativeMenuSetting::Effects || setting == NativeMenuSetting::Voice) {
                if (music_pause.pause()) cd.pause();
            }
        }
        sim.native_overlays().live_calls.clear();
        cd.update(); // FUN_10030bb0 replays a finished track.
        // FUN_1002ff30: the music setting is the CD volume, live while the slider moves.
        cd.set_volume(std::min(0xffff,sim.native_overlays().engine[static_cast<std::size_t>(NativeMenuSetting::Music)]));
        int width{}, height{};
#ifdef MECH2_HAS_VULKAN
        if (gpu) SDL_Vulkan_GetDrawableSize(window.get(), &width, &height);
        else
#endif
        sdl_check(SDL_GetRendererOutputSize(renderer.get(), &width, &height), "Read play window size");
        if (fullscreen_frame) std::tie(width, height) = *fullscreen_frame; // Scaled to the screen.
        // The row shows the throttle decay as Keypad + last left it, and its changes are from that:
        // a row put back to the saved value still has to take.
        if (port_menu && modern) {
            sim.native_overlays().engine[static_cast<std::size_t>(NativeMenuSetting::ThrottleDecay)] = modern->throttle_decay();
            port_settings.controls.throttle_decay = modern->throttle_decay();
        }
        if (width > 0 && height > 0) render_sim_frame(renderer.get(), width, height, texture);
        if (port_menu)
            if (const auto next = take_port_menu_changes(sim.native_overlays(), port_settings)) apply_port_settings(*next);
        if (options.frame_stall_ms > 0) SDL_Delay(static_cast<Uint32>(options.frame_stall_ms));
        // Pace the passes to 60 a second (the original runs at 2 to 3 ticks a frame). Each pass
        // has a deadline 1/60 s after the last one's, and the sleep rounds up to it: SDL_Delay
        // takes whole milliseconds, and a sleep of the remainder rounded down gave 16 ms passes,
        // 62.5 a second, wherever sleeping is exact (Windows, Wine). A pass that ends after
        // its deadline starts the schedule again from now rather than catching up.
        const auto pass_end = SDL_GetPerformanceCounter();
        const double spent = static_cast<double>(pass_end - pass_counter) / counter_rate;
        busy_seconds += spent;
        pass_deadline += pass_period;
        if (pass_end >= pass_deadline) pass_deadline = pass_end;
        else SDL_Delay(static_cast<Uint32>(std::ceil(static_cast<double>(pass_deadline - pass_end) * 1000.0 / counter_rate)));
        if (options.run_seconds &&
            static_cast<double>(SDL_GetPerformanceCounter() - loop_counter) / counter_rate >= *options.run_seconds)
            running = false;
    }
    if (options.run_seconds) {
        // Game time stepped up to the last pass against the wall-clock time to that pass.
        // busy: the passes' own time (simulation, frame, stall) without the pacing sleep, so
        // passes / busy is the rate the loop could run at unpaced.
        std::printf("realtime: wall=%.4f game_ticks=%u passes=%ld clamped=%ld lost=%.4f busy=%.4f\n",
            static_cast<double>(final_pass_counter - loop_counter) / counter_rate,
            static_cast<unsigned>(sim.simulation_ticks() - loop_ticks), passes, clamped, lost_seconds, busy_seconds);
        if (modern) print_modern_report(static_cast<double>(final_pass_counter - loop_counter) / counter_rate, input, sim);
        int window_w{}, window_h{};
        SDL_GetWindowSize(window.get(), &window_w, &window_h);
        std::printf("settings window=%dx%d fullscreen=%d relative=%d scheme=%s sensitivity=%.2f invert=%d decay=%d groups=%d legs=%d\n",
            window_w, window_h, port_settings.display.fullscreen,
            SDL_GetRelativeMouseMode() == SDL_TRUE, modern ? "modern" : "classic", port_settings.controls.mouse_sensitivity,
            port_settings.controls.invert_mouse, modern ? modern->throttle_decay() : port_settings.controls.throttle_decay,
            port_settings.controls.weapon_groups_by_type, port_settings.controls.mouse_turns_legs);
        std::fflush(stdout);
    }
    write_mission_results();
    return 0;
}
void run_shell(ShellRunner& shell) {
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) sdl_error("Initialize SDL video");
    struct VideoCleanup { ~VideoCleanup() { SDL_QuitSubSystem(SDL_INIT_VIDEO); } } video_cleanup;
    // The client area: the menu bar (ShellMenuBar) above the 640 x 480 frame. The display
    // settings (a port extension) size the window: the largest whole multiple of the client
    // area that fits the chosen resolution, or the whole screen, scaled in whole steps.
    constexpr int kWindowHeight = ShellMenuBar::kHeight + ShellCanvas::kHeight;
    const auto window_scale = [](const DisplaySettings& display) {
        return std::max(1, std::min(display.width / ShellCanvas::kWidth, display.height / kWindowHeight));
    };
    DisplaySettings display = shell.display_settings();
    Window window(SDL_CreateWindow("MechWarrior 2", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        ShellCanvas::kWidth * window_scale(display), kWindowHeight * window_scale(display),
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI | (display.fullscreen ? static_cast<Uint32>(SDL_WINDOW_FULLSCREEN_DESKTOP) : 0u)),
        SDL_DestroyWindow);
    if (!window) sdl_error("Create shell window");
    Renderer renderer(SDL_CreateRenderer(window.get(), -1, 0), SDL_DestroyRenderer);
    if (!renderer) sdl_error("Create shell renderer");
    SDL_RenderSetLogicalSize(renderer.get(), ShellCanvas::kWidth, kWindowHeight);
    SDL_RenderSetIntegerScale(renderer.get(), SDL_TRUE);
    using Texture = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;
    Texture texture(SDL_CreateTexture(renderer.get(), SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STREAMING,
        ShellCanvas::kWidth, kWindowHeight), SDL_DestroyTexture);
    if (!texture) sdl_error("Create shell texture");
    // Movie sound through a queued SDL device opened for each movie's format.
    SDL_AudioDeviceID audio = 0;
    const ShellMovie* audio_movie = nullptr;
    const bool have_audio = SDL_InitSubSystem(SDL_INIT_AUDIO) == 0;
    // The shell's samples on a device of their own.
    SDL_AudioDeviceID samples = 0;
    if (have_audio) {
        SDL_AudioSpec want{};
        want.freq = static_cast<int>(ShellSound::kRate);
        want.format = AUDIO_S16SYS;
        want.channels = 1;
        want.samples = 1024;
        samples = SDL_OpenAudioDevice(nullptr, 0, &want, nullptr, 0);
        if (samples) SDL_PauseAudioDevice(samples, 0);
    }
    // The gamepads sim-main reads as joystick1.. (SDL game controllers in index order), as a
    // joystick with Z, R, U and V, a four-way hat and the buttons before the d-pad.
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) == 0) {
        std::vector<GiddiJoystick> joysticks;
        for (int i = 0; i < SDL_NumJoysticks(); ++i)
            if (SDL_IsGameController(i)) {
                const char* name = SDL_GameControllerNameForIndex(i);
                joysticks.push_back({name ? name : "", 0x3f, SDL_CONTROLLER_BUTTON_DPAD_UP});
            }
        shell.set_joysticks(std::move(joysticks));
        SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
    }
    shell.sound_output(samples != 0);
    if (samples) { // The music through FluidSynth, when a SoundFont is found.
        std::string note;
        if (auto synth = make_fluid_synth(find_soundfont(shell.directory()), ShellSound::kRate, note))
            shell.music().set_synth(std::move(synth));
        std::cout << "shell: " << note << '\n';
    }
    int mouse_x = -1, mouse_y = -1;
    SDL_StartTextInput();
    auto last = SDL_GetTicks();
    for (bool running = true; running;) {
        bool click = false, key = false;
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) shell.flee(); // The Clan menu's "Flee to Windows".
            // Modern Controls: raw inputs for rebinding. While it waits for one, a mouse button
            // goes to it alone, not to the menu bar or as a click.
            if (event.type == SDL_KEYDOWN || event.type == SDL_KEYUP) {
                // It hears a held key once: Escape's repeats would go on from cancelling a wait to
                // closing the screen, and a bound key's would act on it.
                if (event.key.repeat != 0 && shell.modern_controls()) continue;
                // A window losing the keyboard hears its held keys go up first (SDL_ResetKeyboard):
                // Alt+Tab ends a wait and binds nothing.
                if (shell.control_capture() && !SDL_GetKeyboardFocus()) shell.type('\x1b');
                const bool waiting = shell.control_capture();
                shell.control_input(static_cast<ModernInput>(event.key.keysym.scancode), event.type == SDL_KEYDOWN);
                if (waiting) { // The wait takes the key, which goes no further; Escape cancels it.
                    if (event.type == SDL_KEYDOWN && event.key.keysym.scancode == SDL_SCANCODE_ESCAPE) shell.type('\x1b');
                    continue;
                }
            } else if ((event.type == SDL_MOUSEBUTTONDOWN || event.type == SDL_MOUSEBUTTONUP) && shell.control_capture()) {
                shell.control_input(static_cast<ModernInput>(0x200 + event.button.button), event.type == SDL_MOUSEBUTTONDOWN);
                continue;
            } else if (event.type == SDL_MOUSEWHEEL) {
                shell.control_wheel(event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -event.wheel.y : event.wheel.y);
            }
            // Window coordinates; the game's are 19 rows lower (the menu bar).
            if (event.type == SDL_MOUSEMOTION) { mouse_x = event.motion.x; mouse_y = event.motion.y; }
            // FUN_10001335 takes the press, not the release.
            if (event.type == SDL_MOUSEBUTTONDOWN && event.button.button == SDL_BUTTON_LEFT) {
                mouse_x = event.button.x; mouse_y = event.button.y;
                if (!shell.menu_click(mouse_x, mouse_y)) click = true;
            }
            if (event.type == SDL_MOUSEBUTTONDOWN && event.button.button == SDL_BUTTON_RIGHT)
                shell.right_click(event.button.x, event.button.y - ShellMenuBar::kHeight);
            if (event.type == SDL_KEYDOWN) {
                key = true;
                if (event.key.keysym.sym == SDLK_RETURN) shell.type('\r');
                else if (event.key.keysym.sym == SDLK_BACKSPACE) shell.type('\b');
                else if (event.key.keysym.sym == SDLK_ESCAPE) shell.type('\x1b');
                else if (event.key.keysym.sym == SDLK_HOME) shell.key_code(0xc2); // FUN_10048371's codes
                else if (event.key.keysym.sym == SDLK_PAGEUP) shell.key_code(0xc4);
                else if (event.key.keysym.sym == SDLK_PAGEDOWN) shell.key_code(0xc5);
            }
            if (event.type == SDL_TEXTINPUT)
                for (const char* c = event.text.text; *c; ++c) shell.type(*c);
        }
        const auto now = SDL_GetTicks();
        shell.step(static_cast<double>(now - last), mouse_x, mouse_y - ShellMenuBar::kHeight, click, key);
        last = now;
        if (!(shell.display_settings() == display)) { // Combat Variables saved new display settings.
            display = shell.display_settings();
            SDL_SetWindowFullscreen(window.get(), display.fullscreen ? static_cast<Uint32>(SDL_WINDOW_FULLSCREEN_DESKTOP) : 0u);
            if (!display.fullscreen) {
                SDL_SetWindowSize(window.get(), ShellCanvas::kWidth * window_scale(display), kWindowHeight * window_scale(display));
                SDL_SetWindowPosition(window.get(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
            }
        }
        for (const auto& line : shell.take_log()) std::cout << "shell: " << line << '\n';
        if (shell.launch() || shell.quit()) running = false; // ShellMain returns 0x401 or 0x402.
        if (have_audio && shell.movie() != audio_movie) {
            if (audio) SDL_CloseAudioDevice(audio);
            audio = 0;
            audio_movie = shell.movie();
            if (audio_movie && audio_movie->video().audio_tracks()[0].present) {
                const auto& track = audio_movie->video().audio_tracks()[0];
                SDL_AudioSpec want{};
                want.freq = static_cast<int>(track.rate);
                want.format = track.sixteen_bit ? AUDIO_S16LSB : AUDIO_U8;
                want.channels = static_cast<Uint8>(track.stereo ? 2 : 1);
                want.samples = 2048;
                audio = SDL_OpenAudioDevice(nullptr, 0, &want, nullptr, 0);
                if (audio) SDL_PauseAudioDevice(audio, 0);
            }
        }
        if (samples) {
            const auto pcm = shell.take_sound();
            // Drop what would queue past a quarter second, so a stall cannot build latency.
            if (!pcm.empty() && SDL_GetQueuedAudioSize(samples) < ShellSound::kRate / 2)
                SDL_QueueAudio(samples, pcm.data(), static_cast<Uint32>(pcm.size() * sizeof(std::int16_t)));
        }
        if (auto* movie = shell.movie()) {
            const auto pcm = movie->take_audio();
            if (audio && !pcm.empty()) SDL_QueueAudio(audio, pcm.data(), static_cast<Uint32>(pcm.size()));
        }
        SDL_ShowCursor(shell.cursor_shown() ? SDL_ENABLE : SDL_DISABLE);
        static_assert(sizeof(RgbColor) == 3, "window_rgb is uploaded as RGB24");
        const auto pixels = shell.window_rgb(mouse_x, mouse_y);
        SDL_UpdateTexture(texture.get(), nullptr, pixels.data(), ShellCanvas::kWidth * 3);
        SDL_RenderClear(renderer.get());
        SDL_RenderCopy(renderer.get(), texture.get(), nullptr, nullptr);
        SDL_RenderPresent(renderer.get());
        SDL_Delay(10);
    }
    if (audio) SDL_CloseAudioDevice(audio);
    if (samples) SDL_CloseAudioDevice(samples);
    if (have_audio) SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

std::filesystem::path program_directory() {
    char* base = SDL_GetBasePath();
    if (!base) return {};
    std::filesystem::path path(base);
    SDL_free(base);
    // SDL ends the path with a separator; drop the empty last element.
    return path.has_filename() ? path : path.parent_path();
}

void missing_game_dialog(const std::string& text, const std::filesystem::path& folder) {
    const SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Open the folder"},
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Quit"},
    };
    const SDL_MessageBoxData box{SDL_MESSAGEBOX_INFORMATION, nullptr, "MechWarrior 2", text.c_str(), 2, buttons, nullptr};
    int pressed = 0;
    if (SDL_ShowMessageBox(&box, &pressed) != 0 || pressed != 1) return;
#ifdef _WIN32
    const std::string target = folder.string(); // ShellExecute takes the path as it is.
#else
    std::string target = "file://";
    for (const unsigned char c : folder.string()) {
        const bool plain = std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~';
        if (plain) target.push_back(static_cast<char>(c));
        else {
            char escaped[4];
            std::snprintf(escaped, sizeof escaped, "%%%02X", c);
            target += escaped;
        }
    }
#endif
    if (SDL_OpenURL(target.c_str()) != 0) std::cerr << "cannot open " << folder.string() << ": " << SDL_GetError() << '\n';
}

void error_dialog(const std::string& text) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "MechWarrior 2", text.c_str(), nullptr);
}


} // namespace mech2
