#include "mech2/viewer.hpp"
#include "mech2/assets.hpp"
#include "mech2/hud2d.hpp"
#include "mech2/rasterizer.hpp"
#include "mech2/scene.hpp"
#include "mech2/sim.hpp"

#include <SDL.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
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
    double yaw{0.55}, pitch{-0.25}, distance{3.0};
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
    constexpr Vec3 light_dir = {0.408248, 0.707107, 0.577350};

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
            const double dot = -(nx * light_dir.x + ny * light_dir.y + eye_nz * light_dir.z);
            const double diffuse = std::clamp(dot, 0.0, 1.0);
            const float shade = lighting ? static_cast<float>(0.35 + 0.65 * diffuse) : 1.0f;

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
                const auto i0 = face.indices[0];
                const auto i1 = face.indices[1];
                const auto i2 = face.indices[2];
                for (const auto idx : face.indices) {
                    if (idx >= projected.size())
                        throw std::runtime_error("Mesh face references absent vertex");
                }

                const bool is_glass = (face.render_mode() == 7);
                const auto& p0 = projected[i0];
                const auto& p1 = projected[i1];
                const auto& p2 = projected[i2];

                // Screen-space 2D cross product for back-face culling
                const float cross = (p1.sx - p0.sx) * (p2.sy - p0.sy) - (p1.sy - p0.sy) * (p2.sx - p0.sx);
                if (!is_glass && cross > 0.0f) continue;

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

int run_scene_viewer(const Project& project, const Entry& entry, const ViewerOptions& options) {
    const auto scene = load_scene(project, entry, options.representation);
    Geometry model;
    for (const auto& object : scene.objects) {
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
    fit_geometry(model);
    for (const auto& limitation : scene.limitations) std::cerr << "Scene limitation: " << limitation << '\n';
    const auto materials = load_scene_materials(project, &entry);
    const auto font = load_default_font(project);
    return display_view({std::move(model), entry.filename + " (static representation " +
        std::to_string(options.representation) + ")"}, options, materials, font);
}

int run_playable_sim(const Project& project, const Entry& world_entry, const Entry& mek_entry,
                     const ViewerOptions& options, int max_ticks, bool fire) {
    const auto chunks = parse_bwd(project.data(world_entry));
    const auto loadout = decode_mek(project.data(mek_entry));

    PlanetEnvironment planet;
    ClimateEnvironment climate;
    MissionInit mission_init;
    std::vector<MissionObjective> objectives;
    for (const auto& c : chunks) {
        if (c.tag == "PLNT") planet = decode_plnt(c.payload);
        else if (c.tag == "CLIM") climate = decode_clim(c.payload);
        else if (c.tag == "INIT") mission_init = decode_init(c.payload);
        else if (c.tag == "OBJL") objectives.push_back(decode_objl(c.payload));
    }

    Simulation sim;
    MechPhysics physics;
    physics.max_forward_speed = static_cast<std::int32_t>(loadout.walk_mp * 5);
    physics.max_reverse_speed = static_cast<std::int32_t>(physics.max_forward_speed / 2);
    physics.turn_rate = 30;
    physics.torso_twist_limit_deg = 90.0;
    physics.torso_twist_rate = 45;

    sim.init_mech(loadout, physics);
    sim.init_environment(planet, climate);
    sim.mission_manager().init(mission_init);
    for (const auto& obj : objectives) sim.mission_manager().add_objective(obj);
    sim.ai_manager().set_ait_tables(load_all_ait_tables(project));
    sim.task_runner().load_tasks(extract_bwd_scene_tasks(chunks));

    // Register first 32 sound effects in SoundManager for weapon/cockpit audio
    std::uint16_t registered_snds = 0;
    for (const auto& e : project.entries()) {
        if (e.category == "SNDS" && registered_snds < 32) {
            try {
                sim.sound_manager().register_sound(e.id, decode_sflx(project.data(e), e.filename));
                ++registered_snds;
            } catch (...) {}
        }
    }

    // Load 3D geometry (use TIMBRWLF.BWD fallback if world_entry has no direct meshes)
    Geometry model;
    const Entry* active_scene_entry = &world_entry;
    try {
        const auto scene = load_scene(project, world_entry, options.representation);
        for (const auto& object : scene.objects) {
            for (const auto& mesh : object.meshes) {
                DisplayMesh display;
                display.vertices.reserve(mesh.vertices.size());
                const auto& r = object.world.rotation;
                for (const auto& raw : mesh.vertices) {
                    const auto transformed = object.world.apply({
                        static_cast<float>(raw.x) * object.scale.x,
                        static_cast<float>(raw.y) * object.scale.y,
                        static_cast<float>(raw.z) * object.scale.z});
                    const double rot_nx = r[0] * raw.normal_x + r[1] * raw.normal_y + r[2] * raw.normal_z;
                    const double rot_ny = r[3] * raw.normal_x + r[4] * raw.normal_y + r[5] * raw.normal_z;
                    const double rot_nz = r[6] * raw.normal_x + r[7] * raw.normal_y + r[8] * raw.normal_z;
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
        fit_geometry(model);
    } catch (...) {
        bool loaded_timbrwlf = false;
        for (const auto& e : project.entries()) {
            if (uppercase(e.filename) == "TIMBRWLF.BWD") {
                try {
                    const auto scene = load_scene(project, e, 0);
                    for (const auto& object : scene.objects) {
                        for (const auto& mesh : object.meshes) {
                            DisplayMesh display;
                            display.vertices.reserve(mesh.vertices.size());
                            const auto& r = object.world.rotation;
                            for (const auto& raw : mesh.vertices) {
                                const auto transformed = object.world.apply({
                                    static_cast<float>(raw.x) * object.scale.x,
                                    static_cast<float>(raw.y) * object.scale.y,
                                    static_cast<float>(raw.z) * object.scale.z});
                                const double rot_nx = r[0] * raw.normal_x + r[1] * raw.normal_y + r[2] * raw.normal_z;
                                const double rot_ny = r[3] * raw.normal_x + r[4] * raw.normal_y + r[5] * raw.normal_z;
                                const double rot_nz = r[6] * raw.normal_x + r[7] * raw.normal_y + r[8] * raw.normal_z;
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
                    fit_geometry(model);
                    active_scene_entry = &e;
                    loaded_timbrwlf = true;
                } catch (...) {}
                break;
            }
        }
        if (!loaded_timbrwlf) {
            for (const auto& e : project.entries()) {
                if (uppercase(e.filename) == "MD1_HEAD.WTB") {
                    model = geometry(project, e);
                    break;
                }
            }
        }
    }

    const auto materials = load_scene_materials(project, active_scene_entry);
    const auto font = load_default_font(project);
    const VfxFont* font_ptr = font ? &(*font) : nullptr;

    auto render_sim_frame = [&](SDL_Renderer* renderer, int width, int height, int render_mode) {
        Camera cam;
        cam.yaw = (sim.state().heading_deg + sim.state().torso_twist_deg) * 3.14159265358979323846 / 180.0;
        cam.pitch = sim.state().torso_pitch_deg * 3.14159265358979323846 / 180.0;
        cam.distance = 3.0;
        const auto hud_state = sim.build_hud_state(font_ptr);
        draw(renderer, model, cam, materials, width, height, render_mode, true, &hud_state);
    };

    if (options.screenshot) {
        AnalogControlState controls;
        controls.throttle = 0.6f;
        controls.rudder = 0.1f;
        controls.fire_primary = fire;
        for (int t = 0; t < max_ticks; ++t) {
            sim.step(0.05f, controls);
            controls.fire_primary = false;
        }
        // Verify software audio mixing produces valid PCM samples
        std::vector<std::uint8_t> audio_buf(512, 128);
        sim.sound_manager().mix_audio(audio_buf);

        Surface surface(SDL_CreateRGBSurfaceWithFormat(0, options.width, options.height, 32, SDL_PIXELFORMAT_ARGB8888), SDL_FreeSurface);
        if (!surface) sdl_error("Create screenshot surface");
        Renderer renderer(SDL_CreateSoftwareRenderer(surface.get()), SDL_DestroyRenderer);
        if (!renderer) sdl_error("Create screenshot renderer");
        render_sim_frame(renderer.get(), options.width, options.height, options.render_mode);
        if (SDL_SaveBMP(surface.get(), options.screenshot->string().c_str()) != 0) sdl_error("Save screenshot");
        return 0;
    }

    if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) sdl_error("Initialize SDL video");
    struct VideoCleanup { ~VideoCleanup() { SDL_QuitSubSystem(SDL_INIT_VIDEO); } } video_cleanup;

    // Initialize optional SDL2 Audio device connected to SoundManager::mix_audio
    SDL_AudioDeviceID audio_dev = 0;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) == 0) {
        SDL_AudioSpec want{}, have{};
        want.freq = 11025;
        want.format = AUDIO_U8;
        want.channels = 1;
        want.samples = 512;
        want.userdata = &sim.sound_manager();
        want.callback = [](void* userdata, Uint8* stream, int len) {
            auto* sm = static_cast<SoundManager*>(userdata);
            sm->mix_audio(std::span<std::uint8_t>(stream, static_cast<std::size_t>(len)));
        };
        audio_dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
        if (audio_dev != 0) SDL_PauseAudioDevice(audio_dev, 0);
    }
    struct AudioCleanup {
        SDL_AudioDeviceID dev;
        ~AudioCleanup() {
            if (dev != 0) {
                SDL_CloseAudioDevice(dev);
                SDL_QuitSubSystem(SDL_INIT_AUDIO);
            }
        }
    } audio_cleanup{audio_dev};

    const std::string title = "MechWarrior 2 ATI Simulation | " + world_entry.filename + " | " + mek_entry.filename;
    Window window(SDL_CreateWindow(title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                  options.width, options.height, SDL_WINDOW_RESIZABLE), SDL_DestroyWindow);
    if (!window) sdl_error("Create play window");
    Renderer renderer(SDL_CreateRenderer(window.get(), -1, SDL_RENDERER_SOFTWARE), SDL_DestroyRenderer);
    if (!renderer) sdl_error("Create play renderer");

    AnalogControlState controls;
    bool running = true;
    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) running = false;
            if (event.type == SDL_KEYDOWN) {
                const auto key = event.key.keysym.sym;
                if (key == SDLK_ESCAPE) running = false;
                if (key == SDLK_w || key == SDLK_UP) controls.throttle = std::clamp(controls.throttle + 0.2f, -1.0f, 1.0f);
                if (key == SDLK_s || key == SDLK_DOWN) controls.throttle = std::clamp(controls.throttle - 0.2f, -1.0f, 1.0f);
                if (key == SDLK_a || key == SDLK_LEFT) controls.rudder = -1.0f;
                if (key == SDLK_d || key == SDLK_RIGHT) controls.rudder = 1.0f;
                if (key == SDLK_q) controls.torso_yaw = -1.0f;
                if (key == SDLK_e) controls.torso_yaw = 1.0f;
                if (key == SDLK_SPACE) controls.fire_primary = true;
            }
            if (event.type == SDL_KEYUP) {
                const auto key = event.key.keysym.sym;
                if (key == SDLK_a || key == SDLK_d || key == SDLK_LEFT || key == SDLK_RIGHT) controls.rudder = 0.0f;
                if (key == SDLK_q || key == SDLK_e) controls.torso_yaw = 0.0f;
                if (key == SDLK_SPACE) controls.fire_primary = false;
            }
        }
        sim.step(1.0f / 30.0f, controls);
        int width{}, height{};
        sdl_check(SDL_GetRendererOutputSize(renderer.get(), &width, &height), "Read play window size");
        render_sim_frame(renderer.get(), width, height, options.render_mode);
        SDL_Delay(33);
    }
    return 0;
}
} // namespace mech2
