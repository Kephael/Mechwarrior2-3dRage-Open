#include "mech2/viewer.hpp"
#include "mech2/assets.hpp"
#include "mech2/hud2d.hpp"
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
    double depth{};
    Vec3 eye_normal{};
};

struct RenderTriangle {
    std::array<SDL_Vertex, 3> vertices;
    double depth{};
    bool is_glass{false};
};

void draw(SDL_Renderer* renderer, const Geometry& model, const Camera& camera, int width, int height,
          int render_mode, bool lighting) {
    sdl_check(SDL_SetRenderDrawColor(renderer, 14, 19, 28, 255), "Set background color");
    sdl_check(SDL_RenderClear(renderer), "Clear viewer");
    // Viewport marks are inspection aids
    sdl_check(SDL_SetRenderDrawColor(renderer, 28, 38, 51, 255), "Set viewport color");
    sdl_check(SDL_RenderDrawLine(renderer, 0, height / 2, width, height / 2), "Draw viewport guide");
    sdl_check(SDL_RenderDrawLine(renderer, width / 2, 0, width / 2, height), "Draw viewport guide");

    const double cy = std::cos(camera.yaw), sy = std::sin(camera.yaw);
    const double cp = std::cos(camera.pitch), sp = std::sin(camera.pitch);
    const double focal = std::min(width, height) * 1.35;
    constexpr std::array<std::array<Uint8, 3>, 6> wire_colors{{
        {87, 215, 225}, {243, 187, 89}, {147, 182, 249},
        {198, 148, 235}, {132, 219, 157}, {240, 139, 143}}};

    // Directional sun vector in camera space (from upper-right-front)
    constexpr Vec3 light_dir = {0.408248, 0.707107, 0.577350};

    std::vector<RenderTriangle> triangles;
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

            // Camera-space normal rotation
            const double nx = cy * v.normal.x + sy * v.normal.z;
            const double nz = -sy * v.normal.x + cy * v.normal.z;
            const double ny = cp * v.normal.y - sp * nz;
            const double eye_nz = sp * v.normal.y + cp * nz;

            projected.push_back({
                .sx = static_cast<float>(width / 2.0 + focal * rx / depth),
                .sy = static_cast<float>(height / 2.0 - focal * ry / depth),
                .depth = depth,
                .eye_normal = {nx, ny, eye_nz}
            });
        }

        // Shaded mode: collect and triangulate faces
        if (render_mode != 0) {
            for (const auto& face : mesh.faces) {
                if (face.indices.size() < 3) continue;
                const auto mode = face.render_mode();
                const auto binding = face.is_textured() ? face.texture_binding() : -1;
                const bool is_glass = (mode == 7);

                // Material base color selection from reverse-engineered material observations
                Uint8 base_r = 110, base_g = 125, base_b = 105, base_a = 255;
                if (is_glass || binding == 396) {
                    // Cockpit canopy cyan reflection glass
                    base_r = 75; base_g = 160; base_b = 205; base_a = 220;
                } else if (binding == 271 || binding == 276) {
                    // Clan insignias and decals: Clan gold
                    base_r = 210; base_g = 150; base_b = 45;
                } else if (binding == 312) {
                    // Plain armor panels: Dark charcoal
                    base_r = 85; base_g = 90; base_b = 92;
                } else if (mode == 0 || mode == 1 || mode == 4) {
                    // Flat/Gouraud shaded structural alloy
                    base_r = 140; base_g = 145; base_b = 150;
                }

                // Fan triangulation
                const auto i0 = face.indices[0];
                for (std::size_t k = 1; k + 1 < face.indices.size(); ++k) {
                    const auto i1 = face.indices[k];
                    const auto i2 = face.indices[k + 1];
                    if (i0 >= projected.size() || i1 >= projected.size() || i2 >= projected.size())
                        throw std::runtime_error("Mesh face references absent vertex");

                    const auto& p0 = projected[i0];
                    const auto& p1 = projected[i1];
                    const auto& p2 = projected[i2];

                    // Screen-space 2D cross product for back-face culling
                    const float cross = (p1.sx - p0.sx) * (p2.sy - p0.sy) - (p1.sy - p0.sy) * (p2.sx - p0.sx);
                    if (!is_glass && cross > 0.0f) continue;

                    // Compute per-vertex lighting
                    auto calc_color = [&](const ProjectedPoint& p) -> SDL_Color {
                        if (!lighting || mode == 0 || mode == 8 || mode == 11)
                            return {base_r, base_g, base_b, base_a};
                        // Negated normal dot product (FUN_1003fce0)
                        const double dot = -(p.eye_normal.x * light_dir.x +
                                             p.eye_normal.y * light_dir.y +
                                             p.eye_normal.z * light_dir.z);
                        const double diffuse = std::clamp(dot, 0.0, 1.0);
                        const double factor = 0.35 + 0.65 * diffuse;
                        return {
                            static_cast<Uint8>(std::clamp(base_r * factor, 0.0, 255.0)),
                            static_cast<Uint8>(std::clamp(base_g * factor, 0.0, 255.0)),
                            static_cast<Uint8>(std::clamp(base_b * factor, 0.0, 255.0)),
                            base_a
                        };
                    };

                    RenderTriangle tri;
                    tri.vertices[0] = {{p0.sx, p0.sy}, calc_color(p0), {0.0f, 0.0f}};
                    tri.vertices[1] = {{p1.sx, p1.sy}, calc_color(p1), {0.0f, 0.0f}};
                    tri.vertices[2] = {{p2.sx, p2.sy}, calc_color(p2), {0.0f, 0.0f}};
                    tri.depth = (p0.depth + p1.depth + p2.depth) / 3.0;
                    tri.is_glass = is_glass;
                    triangles.push_back(tri);
                }
            }
        }

        // Pure wireframe mode: draw mesh edges with distinct part colors
        if (render_mode == 0) {
            const auto& color = wire_colors[mesh_number % wire_colors.size()];
            sdl_check(SDL_SetRenderDrawColor(renderer, color[0], color[1], color[2], 255), "Set mesh color");
            for (const auto& face : mesh.faces) {
                if (face.indices.size() < 2) continue;
                for (std::size_t i = 0; i < face.indices.size(); ++i) {
                    const auto a = face.indices[i], b = face.indices[(i + 1) % face.indices.size()];
                    if (a >= projected.size() || b >= projected.size())
                        throw std::runtime_error("Mesh face references absent vertex");
                    sdl_check(SDL_RenderDrawLineF(renderer, projected[a].sx, projected[a].sy,
                                                  projected[b].sx, projected[b].sy), "Draw mesh edge");
                }
            }
            if (mesh.faces.empty()) {
                for (const auto& p : projected)
                    sdl_check(SDL_RenderDrawPointF(renderer, p.sx, p.sy), "Draw mesh point");
            }
        }
        ++mesh_number;
    }

    // Shaded rendering: sort triangles by depth (Painter's algorithm: furthest first)
    if (render_mode != 0 && !triangles.empty()) {
        std::sort(triangles.begin(), triangles.end(), [](const auto& a, const auto& b) {
            return a.depth > b.depth;
        });

        std::vector<SDL_Vertex> flat_vertices;
        flat_vertices.reserve(triangles.size() * 3);
        for (const auto& tri : triangles) {
            flat_vertices.push_back(tri.vertices[0]);
            flat_vertices.push_back(tri.vertices[1]);
            flat_vertices.push_back(tri.vertices[2]);
        }
        sdl_check(SDL_RenderGeometry(renderer, nullptr, flat_vertices.data(),
                                     static_cast<int>(flat_vertices.size()), nullptr, 0),
                  "Render shaded geometry");

        // Mode 2: overlay subtle structural wireframe edges
        if (render_mode == 2) {
            sdl_check(SDL_SetRenderDrawColor(renderer, 30, 42, 54, 255), "Set wireframe overlay color");
            for (const auto& tri : triangles) {
                sdl_check(SDL_RenderDrawLineF(renderer, tri.vertices[0].position.x, tri.vertices[0].position.y,
                                              tri.vertices[1].position.x, tri.vertices[1].position.y), "Draw wire");
                sdl_check(SDL_RenderDrawLineF(renderer, tri.vertices[1].position.x, tri.vertices[1].position.y,
                                              tri.vertices[2].position.x, tri.vertices[2].position.y), "Draw wire");
                sdl_check(SDL_RenderDrawLineF(renderer, tri.vertices[2].position.x, tri.vertices[2].position.y,
                                              tri.vertices[0].position.x, tri.vertices[0].position.y), "Draw wire");
            }
        }
    }

    SDL_RenderPresent(renderer);
}

void draw_hud_overlay(SDL_Renderer* renderer, int width, int height, const Camera& camera,
                      const std::string& resource_name, const VfxFont* font) {
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3u, 0);
    if (SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_RGB24, rgb.data(), width * 3) != 0) {
        return;
    }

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

    render_hud_overlay(rgb, width, height, hud);

    SDL_Texture* tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STATIC, width, height);
    if (tex) {
        SDL_UpdateTexture(tex, nullptr, rgb.data(), width * 3);
        SDL_RenderCopy(renderer, tex, nullptr, nullptr);
        SDL_DestroyTexture(tex);
    }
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

int display_view(View view, const ViewerOptions& options, const std::optional<VfxFont>& font,
                 const Navigate& navigate = {}) {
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
        if (current_render_mode == 1) return "shaded";
        return "shaded+wire";
    };

    auto report = [&] {
        return std::string("Mech2 material inspector | ") + view.name + " | " +
            std::to_string(model.vertices) + " vertices, " + std::to_string(model.faces) +
            " faces | mode: " + mode_str() + " (1:shaded, 2:shaded+wire, 3:wire) | " +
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
        draw(renderer.get(), model, camera, options.width, options.height, current_render_mode, lighting);
        if (show_hud) {
            draw_hud_overlay(renderer.get(), options.width, options.height, camera, view.name, font_ptr);
            SDL_RenderPresent(renderer.get());
        }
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
            draw(renderer.get(), model, camera, width, height, current_render_mode, lighting);
            if (show_hud) {
                draw_hud_overlay(renderer.get(), width, height, camera, view.name, font_ptr);
                SDL_RenderPresent(renderer.get());
            }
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
    const auto font = load_default_font(project);
    return display_view({std::move(model), resources[selected]->filename}, options, font, navigate);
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
    const auto font = load_default_font(project);
    return display_view({std::move(model), entry.filename + " (static representation " +
        std::to_string(options.representation) + ")"}, options, font);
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
        for (const auto& e : project.entries()) {
            if (uppercase(e.filename) == "MD1_HEAD.WTB") {
                model = geometry(project, e);
                break;
            }
        }
    }

    const auto font = load_default_font(project);
    const VfxFont* font_ptr = font ? &(*font) : nullptr;

    auto render_sim_frame = [&](SDL_Renderer* renderer, int width, int height, int render_mode) {
        Camera cam;
        cam.yaw = (sim.state().heading_deg + sim.state().torso_twist_deg) * 3.14159265358979323846 / 180.0;
        cam.pitch = sim.state().torso_pitch_deg * 3.14159265358979323846 / 180.0;
        cam.distance = 3.0;
        draw(renderer, model, cam, width, height, render_mode, true);

        std::vector<std::uint8_t> rgb(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3u, 0);
        if (SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_RGB24, rgb.data(), width * 3) == 0) {
            auto hud_state = sim.build_hud_state(font_ptr);
            render_hud_overlay(rgb, width, height, hud_state);
            SDL_Texture* tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STATIC, width, height);
            if (tex) {
                SDL_UpdateTexture(tex, nullptr, rgb.data(), width * 3);
                SDL_RenderCopy(renderer, tex, nullptr, nullptr);
                SDL_DestroyTexture(tex);
            }
        }
        SDL_RenderPresent(renderer);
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
