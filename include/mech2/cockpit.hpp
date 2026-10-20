#pragma once

#include "mech2/hud2d.hpp"
#include "mech2/rasterizer.hpp"
#include "mech2/scene.hpp"
#include "mech2/sim.hpp"

#include <optional>
#include <string>
#include <vector>

namespace mech2 {

enum class CockpitViewMode { Cockpit, FullScreen };

// World units are the same units used by BWD vertices and Simulation. Positive
// pitch follows mode 0 of 1002e150 (looks down); no meter conversion is applied.
class CockpitCamera {
public:
    CockpitCamera() noexcept;
    void update(const math::Vec3& position, float heading_deg, float torso_twist_deg,
                float torso_pitch_deg, float eye_height = 0.0f) noexcept;
    math::Vec3 world_to_camera(const math::Vec3& point) const noexcept;
    math::Vec3 direction_to_camera(const math::Vec3& direction) const noexcept;
    std::optional<math::Vec3> camera_to_screen(const math::Vec3& point,
                                             float width, float height) const noexcept;
    std::optional<math::Vec3> world_to_screen(const math::Vec3& point,
                                            float width, float height) const noexcept;
    float horizon_screen_y(float height) const noexcept;
    bool is_sphere_visible(const math::Vec3& center, float radius) const noexcept;
    bool is_aabb_visible(const Aabb3d& bounds) const noexcept;
    const math::Vec3& eye_position() const noexcept { return transform_.translation; }
    float yaw_deg() const noexcept { return yaw_; }
    float pitch_deg() const noexcept { return pitch_; }
    float fov_deg() const noexcept;
    float focal_length(float width) const noexcept;
    float near_clip() const noexcept { return near_; }
    float far_clip() const noexcept { return far_; }
    void set_fov_deg(float degrees) noexcept;
    void set_clip_planes(float near_z, float far_z) noexcept;
    // 1002e820 uses cam+18 as normalized focal length (clamped .5..16),
    // and multiplies vertical focal length by cam+44.
    void set_projection_scale(float normalized_focal, float vertical_scale) noexcept;
    float vertical_scale() const noexcept { return vertical_scale_; }
    // 10002370 sets vertical scale to (height / width) * 1.3333334.
    void set_aspect_ratio(float aspect) noexcept;
    void set_viewport(int width, int height) noexcept;
private:
    math::Transform transform_;
    float yaw_{}, pitch_{}, normalized_focal_{1.0f}, near_{64.0f}, far_{150000.0f}, aspect_{1.6f}, vertical_scale_{0.833333375f};
    bool clip_override_{};
};

struct CockpitResources {
    CockpitLayout layout;
    DamageDiagram damage_diagram;
    std::optional<XycTable> ego_xyc, topline_xyc, botmline_xyc;
    // MON_01..MON_15 share a rectangle; preserve them without assuming 15 displays.
    std::vector<XycTable> mfd_frames;
    std::optional<VfxFont> font;
    std::optional<VfxShapeTable> paperdoll_shapes;
    bool has_layout{}, has_damage_diagram{};
};
CockpitResources load_cockpit_resources(const Project& project,
                                       const std::string& mek_filename = "TIMBRWLF.MEK");

struct CockpitRenderOptions {
    CockpitViewMode view_mode{CockpitViewMode::Cockpit};
    bool enable_lighting{true};
    bool enable_cockpit_frame{true};
    bool enable_hud{true};
    float radar_range{175000.0f}; // native world units, not meters
    float near_z{1.0f};
    std::int32_t ignored_scene_root{-1}; // player GPS subtree in first person
};

void render_sky_and_horizon(SoftwareFramebuffer&, const CockpitCamera&,
                            const PlanetEnvironment&, const SceneMaterialContext&) noexcept;
void render_world_scene_geometry(SoftwareFramebuffer&, const CockpitCamera&, const Scene&,
                                  const SceneMaterialContext&, const SunLight&,
                                  const PlanetEnvironment&, const CockpitRenderOptions& = {});
// Actual NPC chassis are already in the bound world Scene. This optional helper
// renders an explicitly supplied model scene, and never substitutes the player's
// chassis or guessed boxes for missing NPC geometry.
void render_world_npc_mechs(SoftwareFramebuffer&, const CockpitCamera&, const Simulation&,
                            const SceneMaterialContext&, const SunLight&, const Scene* = nullptr);
void render_combat_projectiles_and_effects(SoftwareFramebuffer&, const CockpitCamera&,
                                          const Simulation&, const ClimateEnvironment&,
                                          float anim_time = 0.0f) noexcept;
// Composites decoded XYC artwork at its own resource coordinates. No synthetic
// canopy geometry is inferred from these 2D HUD resources.
void render_cockpit_canopy_frame(SoftwareFramebuffer&, const CockpitResources&,
                                 const SceneMaterialContext&,
                                 CockpitViewMode = CockpitViewMode::Cockpit) noexcept;
void render_cockpit_hud_and_mfds(SoftwareFramebuffer&, const CockpitCamera&,
                                const CockpitResources&, const Simulation&,
                                const CockpitRenderOptions& = {},
                                const Palette* palette = nullptr);
void render_first_person_cockpit(SoftwareFramebuffer&, const CockpitCamera&,
                                 const CockpitResources&, const Simulation&, const Scene*,
                                 const SceneMaterialContext&, const PlanetEnvironment&,
                                 const ClimateEnvironment&, const SunLight&,
                                 const Scene* mech_model_scene = nullptr,
                                 const CockpitRenderOptions& = {});
} // namespace mech2
