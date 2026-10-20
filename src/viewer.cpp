#include "mech2/chassis.hpp"
#include "mech2/cockpit.hpp"
#include "mech2/viewer.hpp"
#include "mech2/assets.hpp"
#include "mech2/hud2d.hpp"
#include "mech2/rasterizer.hpp"
#include "mech2/scene.hpp"
#include "mech2/sim.hpp"
#include "mech2/native_net.hpp"

#include <SDL.h>
#include <algorithm>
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
#include <string>
#include <vector>

namespace mech2 {
namespace {
using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)>;
using Renderer = std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)>;
using Window = std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)>;

[[noreturn]] void sdl_error(const char* operation) {
    throw std::runtime_error(std::string(operation) + ": " + SDL_GetError());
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

// Native key word (DAT_1008de64) of an SDL key: the unshifted ASCII key, 8/0x0d/0x1b, F1..F12
// as 0xb1..0xbc, and CTRL 0x100, SHIFT 0x200, ALT 0x400. Other keys yield 0.
std::uint16_t native_key_word(const SDL_Keysym& keysym) {
    std::uint16_t code = 0;
    const auto sym = keysym.sym;
    if (sym >= 0x08 && sym < 0x7f) code = static_cast<std::uint16_t>(sym);
    else if (sym >= SDLK_F1 && sym <= SDLK_F12) code = static_cast<std::uint16_t>(0xb1 + (sym - SDLK_F1));
    if (code == 0) return 0;
    if (keysym.mod & KMOD_CTRL) code |= kNativeKeyCtrl;
    if (keysym.mod & KMOD_SHIFT) code |= kNativeKeyShift;
    if (keysym.mod & KMOD_ALT) code |= kNativeKeyAlt;
    return code;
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
        local.update(clock, ticks, sim.network_state(), objects, events);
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

// The FUN_100360a0 commands routed while networked; the viewer keeps its own prototype
// bindings for the rest until GAMEKEY.MAP is wired (milestone 7).
bool network_command(CommandId command) {
    switch (command) {
    case CommandId::StarmateMenu: case CommandId::StarmateOneMenu: case CommandId::StarmateTwoMenu:
    case CommandId::StarmateThreeMenu: case CommandId::StarmateFourMenu: case CommandId::StarmateFiveMenu:
    case CommandId::StarmateSixMenu: case CommandId::StarmateSevenMenu: case CommandId::DisplayObjectives:
    case CommandId::Spacebar: case CommandId::ExitSim: case CommandId::MainMenu:
        return true;
    default:
        return false;
    }
}
} // namespace

int run_playable_sim(const Project& project, const Entry& world_entry, const Entry& mek_entry,
                     const ViewerOptions& options, int max_ticks, bool fire) {
    const auto chunks = parse_bwd(project.data(world_entry));
    const auto loadout = decode_mek(project.data(mek_entry));

    PlanetEnvironment planet;
    ClimateEnvironment climate;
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
    const auto music_track = native_music_track(project, native_mission_music(project, world_entry));
    Simulation sim;
    sim.attach_sound(&sound);
    const auto chassis = load_mech_chassis(project, mek_entry);
    sim.init_mech(loadout, chassis.physics);
    sim.init_environment(planet, climate);
    sim.bind_player_model(project, *chassis.model);
    sim.mission_manager().init(mission_init);
    for (const auto& obj : objectives) sim.mission_manager().add_objective(obj);
    sim.ai_manager().set_ait_tables(load_all_ait_tables(project));
    sim.task_runner().load_tasks(extract_bwd_scene_tasks(chunks));


    // The EYEO node supplies the eye in chassis coordinates and native world
    // units. Never normalize world geometry as the inspection viewer does.
    const auto player_scene = load_scene(project, *chassis.model, 0);
    const auto eye_node = std::find_if(player_scene.objects.begin(), player_scene.objects.end(),
        [&](const auto& object) { return object.id == player_scene.eye_object_id; });
    if (eye_node == player_scene.objects.end()) throw std::runtime_error("Chassis has no EYEO camera node");
    const auto eye_offset = eye_node->world.translation;
    auto world_scene = load_world_scene(project, world_entry, options.representation);
    sim.bind_world_scene(&world_scene, project);
    auto materials = load_scene_materials(project, &world_entry);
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
    {
        const auto initial = raw_palette(palette_slots[0]);
        palette_fade.start(initial, initial, 0, 1);
        palette_fade.step = palette_fade.steps;
    }
    // FUN_1002abe0 -> FUN_1002a970: a fade also selects the polygon light color.
    auto begin_fade = [&](const NativeDayClock::Fade& fade) {
        const auto target = raw_palette(palette_slots[fade.slot]);
        if (target.size() != 768) return;
        const auto from = palette_fade.current;
        palette_fade.start(from, target, fade.ticks, sim.last_elapsed_ticks());
        const auto light = native_light_color(fade.slot);
        materials.light_color_enabled = light.enabled;
        materials.light_color = {light.r, light.g, light.b};
    };
    auto advance_palette = [&]() {
        // Instrument 0 damage (DAT_101124c0 +6 > 0) blocks and cancels night vision.
        const bool instrument0_damaged = sim.native_hud().instrument_damage[kInstrumentPanel] > 0;
        int toggles = sim.take_night_vision_toggles();
        if (planet.day_period_seconds <= 0 || !mission_palette) return;
        for (; toggles > 0; --toggles) {
            const bool was_on = day_clock.night_vision;
            if (const auto fade = day_clock.toggle_night_vision(instrument0_damaged)) begin_fade(*fade);
            if (!was_on && day_clock.night_vision) sim.report_night_vision();
        }
        if (const auto fade = day_clock.update(sim.simulation_ticks(), instrument0_damaged)) begin_fade(*fade);
        if (!palette_fade.active()) return;
        palette_fade.advance();
        materials.palette = decode_pal(palette_fade.current);
        materials.palette_floats = build_palette_float_table(materials.palette);
    };
    const auto cockpit = load_cockpit_resources(project, mek_entry.filename);
    CockpitRenderOptions render_options;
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
    std::string hud_title;
    // DAT_101824dc for positional sounds: the EYEO eye and the torso yaw; DAT_10182988 is 1
    // in this internal cockpit view.
    auto update_listener = [&]() {
        const auto& state = sim.state();
        const auto pose = math::make_transform({state.torso_pitch_deg,
            state.heading_deg + state.torso_twist_deg, 0}, {state.pos_x, state.pos_y, state.pos_z});
        sim.set_sound_listener({pose.apply(eye_offset), state.heading_deg + state.torso_twist_deg, true});
    };
    update_listener();
    render_options.overlays = &sim.native_overlays();
    sim.set_native_debug(options.debug);
    { // Menu getters read engine state: DAT_10182508/0c, and textures the port draws (0x10063a70 falls back to 1).
        auto& engine = sim.native_overlays().engine;
        engine[static_cast<std::size_t>(NativeMenuSetting::FilterTextures)] = 1;
        engine[static_cast<std::size_t>(NativeMenuSetting::ObjectTextmaps)] = 1;
        engine[static_cast<std::size_t>(NativeMenuSetting::TerrainTextmaps)] = 1;
        engine[static_cast<std::size_t>(NativeMenuSetting::Effects)] = kNativeSoundMaster;
        engine[static_cast<std::size_t>(NativeMenuSetting::Voice)] = kNativeSoundMaster;
        engine[static_cast<std::size_t>(NativeMenuSetting::Music)] = kNativeSoundMaster;
    }
    std::int64_t camera_clock = sim.simulation_ticks();
    std::optional<SoftwareFramebuffer> framebuffer;
    using Texture = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;
    auto render_sim_frame = [&](SDL_Renderer* renderer, int width, int height, Texture& texture) {
        if (!texture || !framebuffer || framebuffer->width() != width || framebuffer->height() != height) {
            framebuffer.emplace(width, height);
            texture.reset(SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB24,
                                            SDL_TEXTUREACCESS_STREAMING, width, height));
            if (!texture) sdl_error("Create cockpit framebuffer texture");
        }
        const auto& state = sim.state();
        const auto pose = math::make_transform({state.torso_pitch_deg,
            state.heading_deg + state.torso_twist_deg, 0}, {state.pos_x, state.pos_y, state.pos_z});
        // FUN_1002cde0 once per frame: the EYEO point is FUN_1002d240's subject eye (roll 0).
        auto& view = sim.native_hud().camera;
        const NativeCameraPose eye{pose.apply(eye_offset), state.torso_pitch_deg, state.heading_deg + state.torso_twist_deg, 0.0f};
        const std::int64_t now = sim.simulation_ticks();
        sim.update_native_camera(eye, now - camera_clock);
        camera_clock = now;
        CockpitCamera camera;
        camera.set_record(view.camera);
        // FUN_10026490 drops the player's own model only in camera mode 0 (DAT_1018297c).
        render_options.ignored_scene_root = view.mode == 0 ? render_options.player_scene_root : -1;
        auto& engine = sim.native_overlays().engine;
        engine[static_cast<std::size_t>(NativeMenuSetting::TexturedSky)] = sky_ground.textured_sky;
        engine[static_cast<std::size_t>(NativeMenuSetting::TexturedGround)] = sky_ground.textured_ground;
        engine[static_cast<std::size_t>(NativeMenuSetting::LightAmplification)] = day_clock.night_vision;
        render_options.display_detail=engine[static_cast<std::size_t>(NativeMenuSetting::DisplayDetail)]?1.0f:2.0f;
        render_options.object_density=engine[static_cast<std::size_t>(NativeMenuSetting::ObjectDensity)]!=0;
        render_options.enable_hud=engine[static_cast<std::size_t>(NativeMenuSetting::Hud)]!=0;
        materials.texture_filter=engine[static_cast<std::size_t>(NativeMenuSetting::FilterTextures)]!=0;
        materials.texture_perspective=engine[static_cast<std::size_t>(NativeMenuSetting::DisplayDetail)]!=0;
        materials.texture_disable_mask=static_cast<std::uint16_t>(
            (engine[static_cast<std::size_t>(NativeMenuSetting::ObjectTextmaps)]?0:0x300)|
            (engine[static_cast<std::size_t>(NativeMenuSetting::TerrainTextmaps)]?0:0x800));
        materials.image_enhancement=engine[static_cast<std::size_t>(NativeMenuSetting::ImageEnhancement)]!=0;
        sim.refresh_native_menu();
        sim.update_render_representations(view.camera.position,
            camera.focal_length(static_cast<float>(width))/(render_options.display_detail*160.0f),view.mode==0);
        render_first_person_cockpit(*framebuffer, camera, cockpit, sim, &world_scene,
                                   materials, planet, climate, sun, nullptr, render_options);
        sky_ground.textured_sky = engine[static_cast<std::size_t>(NativeMenuSetting::TexturedSky)] != 0;
        sky_ground.textured_ground = engine[static_cast<std::size_t>(NativeMenuSetting::TexturedGround)] != 0;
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
        sdl_check(SDL_UpdateTexture(texture.get(), nullptr, framebuffer->rgb().data(), width * 3), "Update cockpit framebuffer");
        sdl_check(SDL_RenderCopy(renderer, texture.get(), nullptr, nullptr), "Present cockpit framebuffer");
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
        for (int t = 0; t < max_ticks; ++t) {
            if (sim.native_paused()) break; // FUN_10009f10: the menu pauses the timer.
            update_listener();
            sim.step(0.05f, controls);
            if (loopback) loopback->frame(sim);
            advance_palette();
            controls.fire_primary = false;
            // SimMain draws a frame per update; the camera filters (FUN_1002cde0) advance per
            // frame, so command runs render each tick for the views to settle.
            if (!options.commands.empty() || !options.keys.empty())
                render_sim_frame(renderer.get(), options.width, options.height, texture);
        }
        // Headless native mix of whatever the steps requested (8-bit stereo, 11025 Hz).
        std::vector<std::uint8_t> audio_buf(1024, 128);
        sound.mix(audio_buf);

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
    Window window(SDL_CreateWindow(title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                  options.width, options.height, SDL_WINDOW_RESIZABLE), SDL_DestroyWindow);
    if (!window) sdl_error("Create play window");
    Renderer renderer(SDL_CreateRenderer(window.get(), -1, SDL_RENDERER_SOFTWARE), SDL_DestroyRenderer);
    if (!renderer) sdl_error("Create play renderer");

    Texture texture(nullptr, SDL_DestroyTexture);
    AnalogControlState controls;
    controls.jumpjets = options.jumpjets;
    bool running = true;
    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) running = false;
            if (event.type == SDL_KEYDOWN && loopback) {
                // FUN_100360a0: the open message prompt (FUN_10035ed0) owns the keyboard.
                const auto word = native_key_word(event.key.keysym);
                const bool typing = sim.native_hud().communication != 0;
                if (word != 0) {
                    const auto command = keymap.lookup_keycode(word);
                    loopback->frame(sim, word, network_command(command) ? command : CommandId::Unknown);
                    if (typing || sim.native_hud().communication != 0) continue;
                }
            }
            if (event.type == SDL_KEYDOWN) {
                const auto key = event.key.keysym.sym;
                const bool shift = (event.key.keysym.mod & KMOD_SHIFT) != 0;
                const bool ctrl = (event.key.keysym.mod & KMOD_CTRL) != 0;
                // VK -> DAT_1008de64 codes (0x10185088); FUN_10063020 keeps the menu's keys.
                std::int32_t code = 0;
                if (key == SDLK_ESCAPE) code = 0x1b;
                else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) code = 0xd;
                else if (key == SDLK_TAB) code = shift ? 0x209 : 9;
                else if (key == SDLK_SPACE) code = 0x20;
                else if (key >= SDLK_0 && key <= SDLK_9) code = 0x30 + (key - SDLK_0);
                else if (key == SDLK_UP) code = 0xc6;
                else if (key == SDLK_DOWN) code = 0xc7;
                else if (key == SDLK_RIGHT) code = 0xc8;
                else if (key == SDLK_LEFT) code = 0xc9;
                if (code != 0 && event.key.repeat == 0 && native_menu_key(sim.native_overlays(), code)) continue;
                // GAMEKEY.MAP: Esc MAIN_MENU, u USER_MENU, c COCKPIT_VIEW, F10 ORDINANCE_VIEW, CTRL+z COCKPIT_RESET_ZOOM.
                if (event.key.repeat == 0) {
                    if (key == SDLK_ESCAPE) sim.dispatch_command(CommandId::MainMenu);
                    if (key == SDLK_u) sim.dispatch_command(CommandId::UserMenu);
                    if (key == SDLK_c) sim.dispatch_command(CommandId::CockpitView);
                    if (key == SDLK_F10) sim.dispatch_command(CommandId::OrdinanceView);
                    if (key == SDLK_z && ctrl) sim.dispatch_command(CommandId::CockpitResetZoom);
                }
                // DAT_1018548c: an open overlay with flag 1 stops the INPUT.MAP controls.
                if (!sim.native_overlays().input_enabled) continue;
                if (key == SDLK_F1) render_options.view_mode = CockpitViewMode::Cockpit;
                if (key == SDLK_F2) render_options.view_mode = CockpitViewMode::FullScreen;
                if (key == SDLK_w || key == SDLK_UP) controls.throttle = std::clamp(controls.throttle + 0.2f, -1.0f, 1.0f);
                if (key == SDLK_s || key == SDLK_DOWN) controls.throttle = std::clamp(controls.throttle - 0.2f, -1.0f, 1.0f);
                if (key == SDLK_a || key == SDLK_LEFT) controls.rudder = -1.0f;
                if (key == SDLK_d || key == SDLK_RIGHT) controls.rudder = 1.0f;
                if (key == SDLK_q) controls.torso_yaw = -1.0f;
                if (key == SDLK_e) controls.torso_yaw = 1.0f;
                // Original INPUT.MAP / GAMEKEY.MAP defaults for the weapon and inspect bytes.
                if (key == SDLK_SPACE) controls.fire_primary = true;
                if (key == SDLK_RETURN && event.key.repeat == 0) controls.weapon_cycle = true;
                if (key == SDLK_NUMLOCKCLEAR) controls.fire_group[0] = true;
                if (key == SDLK_KP_DIVIDE) controls.fire_group[1] = true;
                if (key == SDLK_KP_MULTIPLY) controls.fire_group[2] = true;
                if (key == SDLK_SEMICOLON) controls.fire_weapon_group = true;
                if (key == SDLK_QUOTE && event.key.repeat == 0) controls.cycle_group = true;
                if (key == SDLK_BACKSLASH && event.key.repeat == 0) controls.toggle_group_fire = true;
                if (shift && key >= SDLK_1 && key <= SDLK_3)
                    controls.add_to_group = static_cast<std::int8_t>(key - SDLK_1);
                if (key == SDLK_i && event.key.repeat == 0) controls.designate = true;
                if (key == SDLK_l && event.key.repeat == 0) sim.dispatch_command(CommandId::Infrared); // GAMEKEY l
                if (key == SDLK_j) controls.jumpjets = true;
                if (key == SDLK_INSERT) controls.jet_left = true;
                if (key == SDLK_PAGEUP) controls.jet_right = true;
                if (key == SDLK_HOME) controls.jet_forward = true;
                if (key == SDLK_END) controls.jet_backward = true;
            }
            if (event.type == SDL_KEYUP) {
                const auto key = event.key.keysym.sym;
                if (key == SDLK_a || key == SDLK_d || key == SDLK_LEFT || key == SDLK_RIGHT) controls.rudder = 0.0f;
                if (key == SDLK_q || key == SDLK_e) controls.torso_yaw = 0.0f;
                if (key == SDLK_SPACE) controls.fire_primary = false;
                if (key == SDLK_NUMLOCKCLEAR) controls.fire_group[0] = false;
                if (key == SDLK_KP_DIVIDE) controls.fire_group[1] = false;
                if (key == SDLK_KP_MULTIPLY) controls.fire_group[2] = false;
                if (key == SDLK_SEMICOLON) controls.fire_weapon_group = false;
                if (key == SDLK_j) controls.jumpjets = false;
                if (key == SDLK_INSERT) controls.jet_left = false;
                if (key == SDLK_PAGEUP) controls.jet_right = false;
                if (key == SDLK_HOME) controls.jet_forward = false;
                if (key == SDLK_END) controls.jet_backward = false;
            }
        }
        if (sim.exit_requested()) running = false; // FLEE TO WINDOWS (DAT_10195ae0).
        if (!sim.native_paused()) { // FUN_10009f10: the in-game menu pauses the timer.
            sim.step(1.0f / 30.0f, controls);
            advance_palette();
        }
        if (loopback) {
            loopback->frame(sim);
            if (sim.net_flow().exit) running = false;
            // FUN_10002cf0 text slots are not drawn yet; show them in the title.
            std::string text = title;
            for (const auto& slot : sim.hud_text().slots)
                if (slot.active) text += " | " + slot.text;
            if (text != hud_title) SDL_SetWindowTitle(window.get(), (hud_title = text).c_str());
        }
        cd.update(); // FUN_10030bb0 replays a finished track.
        cd.set_volume(std::min(0xffff,sim.native_overlays().engine[static_cast<std::size_t>(NativeMenuSetting::Music)]));
        // Type-2 actions and GAMEKEY commands are one-update pulses.
        controls.weapon_cycle = controls.cycle_group = controls.toggle_group_fire = controls.designate = false;
        controls.add_to_group = -1;
        int width{}, height{};
        sdl_check(SDL_GetRendererOutputSize(renderer.get(), &width, &height), "Read play window size");
        render_sim_frame(renderer.get(), width, height, texture);
        SDL_Delay(33);
    }
    return 0;
}
} // namespace mech2
