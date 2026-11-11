#pragma once

#include "mech2/hud2d.hpp"
#include "mech2/native_hud.hpp"
#include "mech2/native_menu.hpp"
#include "mech2/rasterizer.hpp"
#include "mech2/scene.hpp"
#include "mech2/sim.hpp"

#include <array>
#include <optional>
#include <unordered_map>
#include <string>
#include <string_view>
#include <vector>

namespace mech2 {

enum class CockpitViewMode { Cockpit, FullScreen };

// World units are the same units used by BWD vertices and Simulation. Positive
// pitch follows mode 0 of 0x1002e150 (looks down); no meter conversion is applied.
class CockpitCamera {
public:
    CockpitCamera() noexcept;
    void update(const math::Vec3& position, float heading_deg, float torso_twist_deg,
                float torso_pitch_deg, float eye_height = 0.0f) noexcept;
    // A native camera record: FUN_1002e150 mode 0 {pitch, heading, roll} and focal (+0x18).
    void set_record(const NativeCameraRecord& record) noexcept;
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
    // Camera +0x40 alone (FUN_1002e9f0): the near plane still follows the viewport.
    void set_far_clip(float far_z) noexcept;
    // 0x1002e820 uses cam+18 as normalized focal length (clamped .5..16),
    // and multiplies vertical focal length by cam+44.
    void set_projection_scale(float normalized_focal, float vertical_scale) noexcept;
    float vertical_scale() const noexcept { return vertical_scale_; }
    // 0x10002370 sets vertical scale to (height / width) * 1.3333334.
    void set_aspect_ratio(float aspect) noexcept;
    void set_viewport(int width, int height) noexcept;
    // Modern displays (a port extension). A frame that is not 4:3 gets square pixels: the
    // native mapping stretches the 4:3 view over any frame (0x10002370's vertical scale), here
    // the focal length comes from the frame's 4:3 part instead (the height's 4:3 width, or the
    // width when the frame is narrower), so a wide frame shows more to the sides and a tall one
    // more above and below. Every frame keeps 640x480's near plane (default_near): natively it
    // is half the focal length in pixels, which from 1280x960 up cuts away the window frames.
    void set_modern_display(bool enabled) noexcept { modern_display_ = enabled; }
    bool modern_display() const noexcept { return modern_display_; }
private:
    // FUN_1002e820: horizontal focal * 0.5 + 1, with the focal length of `width` (on a modern
    // display, of a 640x480 frame).
    float default_near(float width) const noexcept;
    math::Transform transform_;
    float yaw_{}, pitch_{}, normalized_focal_{1.0f}, near_{64.0f}, far_{150000.0f}, aspect_{1.6f}, vertical_scale_{0.833333375f};
    bool clip_override_{};
    bool modern_display_{};
    float projection_width_{}; // The focal length's width with square pixels; 0 uses the caller's.
    float viewport_width_{}, viewport_height_{};
};

struct CockpitResources {
    CockpitLayout layout;
    DamageDiagram damage_diagram;
    std::optional<XycTable> ego_xyc, topline_xyc, botmline_xyc;
    // MON_01..MON_15 share a rectangle; preserve them without assuming 15 displays.
    std::vector<XycTable> mfd_frames;
    std::optional<VfxFont> font;
    std::optional<VfxShapeTable> paperdoll_shapes;
    // Native instrument resources: every SHP by resource ID (HUD shapes are base +
    // DAT_101791e4), FONT 1..3 (BASE6X7 per resolution) and the chassis paperdoll.
    std::unordered_map<std::int32_t, VfxShapeTable> hud_shapes;
    std::array<std::optional<VfxFont>, 3> hud_fonts;
    NativeHudPaperdoll paperdoll;
    // ANM2 records of MW2PIT.BWD, the PITF document of every mech BWD (FUN_10002120).
    std::vector<NativeHudAnimationRecord> hud_animations;
    bool has_layout{}, has_damage_diagram{};
};
// `chassis` is a MEK (its MECH.MTB model) or the model BWD itself: the player's GPS model,
// whose HUDF FUN_1003bb70 reads, when the mission names one.
CockpitResources load_cockpit_resources(const Project& project,
                                       const std::string& chassis = "TIMBRWLF.MEK");

// FUN_10027460 SKYGND.PAR entry for the mission (first line whose 4-character
// `mission=` prefix matches) and the per-frame sky scroll of FUN_10027760.
struct NativeSkyGround {
    float tile_sky{12.0f};      // DAT_10182428 (sky quad UV extent).
    float skirt_v{2.4f};        // DAT_1018242c = tile_sky * 0.2 (backdrop V extent).
    float tile_ground{50.0f};   // DAT_10182430 (ground quad UV extent).
    float scroll{0.0012f};      // DAT_100e5170 = tile_sky * anim_rate, per frame.
    float u0{0.0f};             // DAT_10182434
    float u1{12.0f};            // DAT_100e4edc
    bool textured_sky{true};    // DAT_10182508 ("Sky" setting, default 1).
    bool textured_ground{true}; // DAT_1018250c ("Ground" setting, default 1).
    NativeSkyFillFlags flags;   // Rewritten each frame by FUN_10027930.
    void advance() noexcept { u0 += scroll; u1 += scroll; }
};
[[nodiscard]] NativeSkyGround parse_skygnd_par(std::string_view text, std::string_view mission);

struct CockpitRenderOptions {
    float display_detail{1.0f}; // DAT_101829b4, FUN_1002e820 denominator.
    bool hide_detail_objects{false}; // DAT_10182988: FUN_1002ec00 rejects subtype 0xa0.
    bool object_density{true}; // FUN_1000e540: subtype 0xc0 visibility.
    bool force_affine_textures{false}; // FUN_10011f50 auxiliary instrument views.
    CockpitViewMode view_mode{CockpitViewMode::Cockpit};
    bool enable_lighting{true};
    bool enable_cockpit_frame{true};
    bool enable_hud{true};
    float radar_range{175000.0f}; // native world units, not meters
    float near_z{1.0f};
    std::int32_t ignored_scene_root{-1}; // subtree to skip (FUN_10026490 keeps the player: REPR 4 in mode 0)
    std::int32_t player_scene_root{-1};  // player GPS subtree for the map codes; ignored_scene_root when unset
    std::int32_t only_scene_root{-1};    // render just this subtree (FUN_10029eb0 target view)
    std::int32_t excluded_scene_root{-1}; // subtree drawn by the backdrop pass instead
    bool unlimited_far{false};           // 0x1002ee20 cull: no far-distance test (far 2^31)
    // The cockpit pass (0x1000498d): FUN_1002e9e0's near plane for the pass (0: the camera's)
    // and the cull 0x1002efd0, which rejects hidden nodes only (no distance or frustum test).
    float near_plane{0.0f};
    bool cull_hidden_only{false};
    bool clear_to_sky{true};
    // Persistent cockpit display state; the simulation's copy is used when null.
    NativeHudState* hud_state{};
    // FUN_1003b6f0 stream for the instrument damage flicker (Simulation::native_random()).
    NativeRandomSequence* hud_random{};
    // Config byte +9: the radar panels and instrument 13. The shipped MW2DIF.CFG
    // has byte 9 set (its bytes 3..5 match the fall-damage/heat/difficulty uses).
    bool hud_panels{true};
    // FUN_10027930 textured sky/ground quads; flat fills only when null.
    NativeSkyGround* sky{};
    // FUN_100631d0 in-game overlays (MAIN_MENU), drawn over the frame when set.
    NativeOverlayState* overlays{};
    // FUN_10029b30 makes the level it draws a node's current WTB (+0x20), which the kind-2/7
    // polygon ray reads: each drawn object's id and its level's first mesh, when set.
    std::vector<std::pair<std::int32_t, std::size_t>>* drawn_levels{};
    // Modern displays (a port extension; off for every native and comparison frame): the main
    // view uses square pixels and 640x480's near plane (CockpitCamera::set_modern_display),
    // and the HUD, menus and messages are laid out for a native 4:3 mode and drawn scaled
    // into the frame's centred 4:3 part (native_display_hud_mapping).
    bool modern_display{false};
};

void render_sky_and_horizon(SoftwareFramebuffer&, const CockpitCamera&,
                            const PlanetEnvironment&, const SceneMaterialContext&,
                            NativeSkyGround* sky = nullptr);
void render_world_scene_geometry(SoftwareFramebuffer&, const CockpitCamera&, const Scene&,
                                  const SceneMaterialContext&, const SunLight&,
                                  const PlanetEnvironment&, const CockpitRenderOptions& = {});
// Actual NPC chassis are already in the bound world Scene. This optional helper
// renders an explicitly supplied model scene, and never substitutes the player's
// chassis or guessed boxes for missing NPC geometry.
void render_world_npc_mechs(SoftwareFramebuffer&, const CockpitCamera&, const Simulation&,
                            const SceneMaterialContext&, const SunLight&, const Scene* = nullptr);
Scene native_combat_scene(const Scene&, std::span<const CombatProjectile>, const NativeEffectPool&);
void render_combat_projectiles_and_effects(SoftwareFramebuffer&, const CockpitCamera&,
    const Simulation&, const Scene&, const SceneMaterialContext&, const SunLight&,
    const CockpitRenderOptions& = {});
// Composites decoded XYC artwork at its own resource coordinates. No synthetic
// canopy geometry is inferred from these 2D HUD resources.
void render_cockpit_canopy_frame(SoftwareFramebuffer&, const CockpitResources&,
                                 const SceneMaterialContext&,
                                 CockpitViewMode = CockpitViewMode::Cockpit) noexcept;
// FUN_1001e610 instruments and the FUN_10022500 forward HUD through native_hud.
// `world` and the material/light context enable the instrument 3D views.
void render_cockpit_hud_and_mfds(SoftwareFramebuffer&, const CockpitCamera&,
                                const CockpitResources&, const Simulation&,
                                const CockpitRenderOptions& = {},
                                const Palette* palette = nullptr,
                                const Scene* world = nullptr,
                                const SceneMaterialContext* materials = nullptr,
                                const SunLight* sun = nullptr,
                                const PlanetEnvironment* planet = nullptr);
void render_first_person_cockpit(SoftwareFramebuffer&, const CockpitCamera&,
                                 const CockpitResources&, const Simulation&, const Scene*,
                                 const SceneMaterialContext&, const PlanetEnvironment&,
                                 const ClimateEnvironment&, const SunLight&,
                                 const Scene* mech_model_scene = nullptr,
                                 const CockpitRenderOptions& = {});
} // namespace mech2
