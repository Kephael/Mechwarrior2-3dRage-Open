#pragma once
#include "mech2/audio.hpp"
#include "mech2/gameplay.hpp"
#include "mech2/input.hpp"
#include "mech2/mission.hpp"
#include "mech2/scene.hpp"
#include "mech2/terrain.hpp"
#include "mech2/weapons.hpp"
#include "mech2/thermal.hpp"
#include "mech2/jump_controls.hpp"
#include "mech2/collision.hpp"
#include "mech2/movement_modifiers.hpp"
#include "mech2/native_random.hpp"
#include "mech2/native_effects.hpp"
#include "mech2/mover_collision.hpp"
#include "mech2/native_gait.hpp"
#include "mech2/native_damage.hpp"
#include "mech2/npc_combat.hpp"
#include "mech2/native_ai.hpp"
#include "mech2/native_hud.hpp"
#include "mech2/native_net.hpp"
#include "mech2/native_sound.hpp"
#include "mech2/native_menu.hpp"
#include "mech2/native_input.hpp"
#include "mech2/movement.hpp"
#include "mech2/mission_orders.hpp"
#include "mech2/mission_stats.hpp"

#include "mech2/ai.hpp"
#include "mech2/cockpit_messages.hpp"
#include "mech2/native_cheats.hpp"
#include "mech2/combat.hpp"
#include "mech2/hud2d.hpp"
#include "mech2/physics_effects.hpp"

#include <algorithm>
#include <array>
#include <span>
#include <utility>
#include <vector>

namespace mech2 {

// FUN_1000bb10 positional sound requests from mover gait tasks, made in the
// controller phase. FUN_1000bae0 passes eyepoint DAT_101824dc minus `position`
// (object +0x50..+0x58) to FUN_100319f0; playback belongs to the audio layer.
struct NativeMoverSoundRequest {
    std::int32_t unit{-1};    // -1 player, otherwise the AI unit index.
    std::int32_t sound{-1};
    math::Vec3 position{};
    bool footstep{};          // World flag 8 (command 0x800); false: FUN_1000bc50 transition.
};

#ifndef MECH2_ACTIVE_PROJECTILE_DEFINED
#define MECH2_ACTIVE_PROJECTILE_DEFINED
struct ActiveProjectile {
    std::size_t weapon_id{0};
    float pos_x{0.0f}, pos_y{0.0f}, pos_z{0.0f};
    float vel_x{0.0f}, vel_y{0.0f}, vel_z{0.0f};
    float life_remaining{0.0f}; // seconds
    float damage{0.0f};
    bool active{true};
};
#endif

struct MechSimState {
    // Spatial coordinates & orientation
    float pos_x{0.0f}, pos_y{0.0f}, pos_z{0.0f};
    float heading_deg{0.0f};     // Legs orientation (0..360)
    float torso_twist_deg{0.0f}; // Torso relative twist (clamped to [-twist_limit, +twist_limit])
    float torso_pitch_deg{0.0f}; // Elevation (-30 to +30)
    float current_speed{0.0f};   // Smoothed forward/reverse command (world units/second)
    math::Vec3 ground_velocity{}; // Ground integration stage (world units/second)
    float vertical_velocity{};   // World units/second; native helpers use world units/tick
    bool grounded{true};
    bool airborne{false};        // Native flag uses a separate clearance threshold
    NativeJumpState jump;
    bool jump_jets_firing{false}; // Thrust selected in this update's physics phase
    math::Vec3 ground_normal{0.0f, 1.0f, 0.0f}; // Current terrain surface normal

    // Heat management
    float current_heat{0.0f};
    float max_heat{100.0f};      // HUD scale; native critical damage region is >100
    bool shutdown{false};
    NativePowerPhase power_phase{NativePowerPhase::Active};
    float movement_damage_multiplier{1.0f}; // Native component-critical field +0xb0.
    bool masc_enabled{};
    math::Vec3 native_proposed_velocity{};
    std::int32_t native_contact_peer{-1};

    // Weapon recycle cooldown timers (seconds remaining per hardpoint)
    std::vector<float> weapon_cooldowns;

    // Active projectiles currently in flight
    std::vector<ActiveProjectile> projectiles;
};

class Simulation {
public:
    Simulation();

    void init_mech(MechLoadout loadout, MechPhysics physics);
    // `view` is the world's VIEW chunk: its far distance becomes the camera's (0x1003bd10).
    void init_environment(PlanetEnvironment planet, ClimateEnvironment climate, ViewportView view = {});
    void set_thermal_difficulty(ThermalDifficulty difficulty) { thermal_difficulty_ = difficulty; }
    void set_falling_damage_enabled(bool enabled) { falling_damage_enabled_ = enabled; }
    // MW2DIF.CFG (DAT_1017f0a4, 0x17 bytes), as SimMain reads it (0x100092e8): +0 unlimited
    // ammo (FUN_10041510), +1 invulnerability (FUN_100175d0, FUN_10016690, FUN_10016360, the
    // MASC malfunction at 0x1001ad3e), +2 area damage to mechs (FUN_10043e30 from
    // FUN_10043bc0), +3 collision and falling damage (FUN_1000c8d0, FUN_100196a0), +4 heat
    // tracking (FUN_10016360, FUN_100445a0), +5 difficulty (FUN_1003efc0's cooling). The
    // defaults are the shipped file's.
    void set_difficulty_config(std::span<const std::uint8_t> bytes);
    // DAT_1018251c = 2 from the xray code: faces draw with 0x2000 added to their class.
    [[nodiscard]] bool xray() const noexcept { return xray_; }
    // DUMP_GIF (FUN_10036440 case 0x5b): true once per request, for the frame FUN_1003e680
    // saves; the "Image saved" bar starts with this call, so the saved frame is without it.
    [[nodiscard]] bool take_image_dump();
    // FUN_1002a970(slot, ticks, 2) requested this frame: the palette jumps to the PALG slot,
    // then FUN_1002a910 fades back to the previous one over `ticks`.
    // FUN_1002a970(slot, ticks, mode): mode 2 jumps to the slot in one step and fades back over
    // `ticks`; mode 1 fades there over ticks / 2 and back over ticks / 2.
    struct PaletteFlash { std::uint8_t slot{}; std::int32_t ticks{}; std::int32_t mode{2}; };
    [[nodiscard]] std::optional<PaletteFlash> take_palette_flash() noexcept { return std::exchange(palette_flash_, std::nullopt); }
    // The frame routine (0x100048db), after FUN_1002e640 has taken the camera's light for the
    // frame being drawn, stores the LITO object's position (FUN_10025970) in the camera's light
    // vector +0x1c. A frame is therefore lit from where the object stood one update earlier,
    // and the first frame from the LITE chunk (nullopt here). Only CHEDPLT1 and TEALPLT1 name
    // one: a point three TSK orbits carry round the origin at 2000 up.
    [[nodiscard]] std::optional<math::Vec3> light_object_position() const noexcept { return light_object_previous_; }
    [[nodiscard]] const std::array<std::uint8_t, 0x17>& difficulty_config() const noexcept { return difficulty_config_; }
    // FUN_10025350 + FUN_100254e0 for a live GT without damage or scoring (the cascade a
    // destroyed parent applies); a hook for tests and scripted events. False when not live.
    bool destroy_ground_target(std::int32_t intact_object_id) {
        if (!building_collider_.destroy_ground_target(intact_object_id, bound_scene_)) return false;
        ground_target_destroyed(intact_object_id);
        return true;
    }
    // Detached parts still flying or lying (DAT_1011a8f0 records in use).
    [[nodiscard]] std::size_t active_chunks() const noexcept {
        return static_cast<std::size_t>(std::count_if(chunks_.begin(), chunks_.end(), [](const auto& c) { return c.active; }));
    }
    void bind_world_scene(Scene* scene);
    // Resolve GPS MEK/model references and bind actual NPC chassis geometry.
    // Also binds the first non-AI GPS placement as the player's spawn point.
    void bind_world_scene(Scene* scene, const Project& project);
    void bind_player_model(const Project& project, const Entry& model);

    // Advances the simulation by delta_time seconds
    void step(float delta_time, const AnalogControlState& controls);
    // Test harness for scripted playthroughs (not an original feature): the native AI
    // pilots the player's mech, running its lance orders and AIT combat rules. Set
    // before bind_world_scene.
    void set_ai_pilot(bool enabled) noexcept { ai_pilot_ = enabled; }
    // SimMain's -OF= / -OE= (DAT_1018e918 / DAT_1018e91c): FUN_100408e0 gives the player's
    // STAR record the first formation name and every other team the second; empty keeps the
    // record's own. Set before bind_world_scene.
    void set_formation_overrides(std::string player, std::string others) {
        player_formation_ = std::move(player); other_formation_ = std::move(others);
    }
    // DAT_10177e80, written to MW2CAR.CFG as SimMain exits (FUN_10044580).
    [[nodiscard]] const NativeMissionStats& mission_stats() const noexcept { return mission_stats_; }
    // Discrete control adapter; GAMEKEY hardware binding is milestone 7.
    void dispatch_command(CommandId command);
    // INFRARED (0xa6) presses since the last call. FUN_10036440 toggles night vision
    // through FUN_100083b0 on the day clock, which the frontend owns.
    [[nodiscard]] int take_night_vision_toggles() noexcept { return std::exchange(night_vision_toggles_, 0); }
    const ThermalPowerState& power_state() const { return thermal_power_; }
    const NativeDamageState& damage_state() const { return native_damage_; }
    const NativeGaitRuntime& gait_state() const { return gait_; }
    // FUN_1000e5b0 runtime of an AI unit's model (GPS order); unbound when absent.
    const NativeGaitRuntime* npc_gait_state(std::size_t unit) const noexcept {
        return unit < npc_models_.size() ? &npc_models_[unit].gait : nullptr;
    }
    // Native sound runtime: while attached, the message queue takes FUN_10030230's voice path
    // and each step plays its requests, updates TSK type 4 emitters (FUN_10031ac0, drawing
    // FUN_10031a50 from native_random()) and services the channels (FUN_10031500).
    void attach_sound(NativeSoundRuntime* runtime);
    // DAT_101824dc eye/yaw and DAT_10182988 used by this and later steps.
    void set_sound_listener(const NativeSoundListener& listener) noexcept { sound_listener_ = listener; }
    // FUN_100083b0(1) once night vision engages: sound 0xb2 and FUN_10030660(0x1c, 1).
    void report_night_vision();
    // Requests the latest attached step played, in request order (including those queued
    // between steps, such as report_night_vision()).
    const std::vector<NativeSoundRequest>& sound_requests() const noexcept { return sound_requests_; }
    [[nodiscard]] std::size_t random_cursor() const noexcept { return random_.cursor(); }
    const std::vector<NativeSoundEmitter>& sound_emitters() const noexcept { return sound_emitters_; }
    // This step's FUN_1000bb10 footstep and FUN_1000bc50 transition sounds.
    const std::vector<NativeMoverSoundRequest>& mover_sound_requests() const noexcept {
        return mover_sound_requests_;
    }
    const std::vector<NativeDamageEvent>& damage_events() const { return damage_events_; }
    void apply_component_critical(std::uint16_t native_zone, std::size_t slot);
    void apply_player_damage(ArmorZone zone, float amount, std::int32_t attacker = -2);
    void set_damage_context(NativeDamageContext context) { damage_context_=context; }
    void set_masc_malfunction_enabled(bool enabled) { masc_malfunction_enabled_=enabled; }
    // Snapshot adapter for native mover contacts. Callers supply registry order,
    // actual MGDF radii, origins and native proposed velocities; no guessed NPC
    // geometry is substituted. The prototype AI does not yet produce snapshots.
    void set_mover_collision_peers(std::int32_t self_id,
                                   std::vector<NativeMoverCollisionPeer> peers);

    // Scripted direct arming of hardpoints by MEK group (0 = all). step() instead runs
    // the native FUN_10040ff0 trigger controller on the control bytes.
    void fire_weapons(int group = 0);
    [[nodiscard]] const NativePlayerWeaponState& player_weapon_state() const noexcept { return player_weapons_; }
    [[nodiscard]] std::vector<NativeNpcWeaponSlot> player_weapon_slots() const; // Mover +0x54 records.
    // Hardpoint (MEK order) held by a native weapon slot, or -1 for an empty slot.
    [[nodiscard]] std::int32_t player_slot_hardpoint(std::size_t slot) const noexcept {
        return slot < player_slot_hardpoint_.size() ? player_slot_hardpoint_[slot] : -1;
    }
    [[nodiscard]] std::int32_t player_weapon_group(std::size_t slot) const noexcept {
        return slot < player_weapon_groups_.size() ? player_weapon_groups_[slot] : -1;
    }
    // A slot's group (0..2) set directly, as ADD_WEAPON_TO_GROUP_n would with the slot selected
    // (the modern controls' default groups, a port extension).
    void set_player_weapon_group(std::size_t slot, std::int32_t group) noexcept {
        if (slot < player_weapon_groups_.size() && group >= 0 && group < 3) player_weapon_groups_[slot] = group;
    }

    // Native cockpit display state (FUN_1001e3c0 instruments, MFD modes, gauge filters)
    // and this frame's instrument inputs in native units.
    NativeHudState& native_hud() noexcept { return native_hud_; }
    const NativeHudState& native_hud() const noexcept { return native_hud_; }
    [[nodiscard]] NativeHudInput native_hud_input() const;
    // Network play: SimMain sets DAT_101842dc only for a session (0x1000928d) and loads
    // MW2NET.CFG; `role` is DAT_10184320 (1 master, 2 slave). Mech slots are DAT_10113e50.
    void set_network(bool network, std::int32_t role, const NativeGameConfig& config, std::int32_t player_slot,
        std::int32_t mech_count);
    [[nodiscard]] bool network() const noexcept { return native_hud_.network; }
    void set_network_role(std::int32_t role) noexcept { net_role_ = role; }
    // FUN_100360a0 for this frame with the native key word (0: none) and its FUN_10038fa0
    // command. Commands, the respawn and the notices are applied; the chat request is
    // returned for the transport.
    NativeNetFrameResult native_frame(std::uint16_t key, CommandId command);
    // FUN_100238a0 for the player (regenerate): armor, ammunition, heat, power and controls
    // reset; the spawn placement is the bound GPS start (see network-observations.md).
    void respawn_player();
    // FUN_10032c00's DA record of the player.
    [[nodiscard]] NativeNetMechState network_state() const;
    // Remote 'Mechs: in a network mission the GPS units with AI 0 after the player's are the
    // other slots' movers (DAT_10113e50[slot]). FUN_10033330 places one from a newer "DA"
    // record and returns whether it applied; FUN_10033db0 arms the weapons a "WE" names
    // (FUN_10041bf0); FUN_10033f60 takes a "CO" impulse, plays 0xf0 and runs FUN_1000c8d0.
    bool apply_remote_state(std::int32_t slot, const NativeNetMechState& state);
    void fire_remote_weapons(std::int32_t slot, std::uint16_t fired);
    void apply_remote_collision(std::int32_t slot, const std::array<std::int32_t, 6>& values);
    // FUN_100238a0(slot, 0) for a remote slot destroyed by "DA" and now powered again.
    void respawn_remote(std::int32_t slot);
    // The unit index of a slot's remote mover, or -1.
    [[nodiscard]] std::int32_t remote_unit(std::int32_t slot) const noexcept;
    // DAT_1008d4b0: the player's weapons whose volley began since the last call (0x10041357).
    [[nodiscard]] std::uint16_t take_fired_weapons() noexcept { return std::exchange(net_fired_, 0); }
    // FUN_10033e50 requests from this update's contacts: {slot, six 16.16 values}.
    [[nodiscard]] std::vector<std::pair<std::int32_t, std::array<std::int32_t, 6>>> take_collision_packets() {
        return std::exchange(pending_collision_packets_, {});
    }
    NativeNetFlow& net_flow() noexcept { return net_flow_; }
    NativeNetScore& net_score() noexcept { return net_score_; }
    [[nodiscard]] const NativeNetScore& net_score() const noexcept { return net_score_; }
    std::array<NativeHudInput::Mech, 8>& net_mechs() noexcept { return net_mechs_; }
    [[nodiscard]] const NativeGameConfig& game_config() const noexcept { return game_config_; }
    // FUN_10002c00 text slots (chat, kills, prompts).
    NativeHudText& hud_text() noexcept { return hud_text_; }
    [[nodiscard]] const NativeHudText& hud_text() const noexcept { return hud_text_; }
    // In-game overlays (FUN_100631d0); overlay 4 is the MAIN_MENU in-game menu.
    NativeOverlayState& native_overlays() noexcept { return native_overlays_; }
    void refresh_native_menu();
    void update_render_representations(math::Vec3 eye,float camera_scale,bool internal_camera);
    // Missions start every mover at +0xa0 = 0, so mechs power up for 1086 + RNG(362) ticks
    // (MECTURX2 for enemies, MECBSYRX when the player is online). Set before init_mech and
    // bind_world_scene; off, the mechs start operational (the component-test fixture).
    void set_mission_power_up(bool enabled) noexcept { mission_power_up_ = enabled; }
    // FUN_1002d240 reads the eye from the EYEO node's animated world matrix
    // (FUN_10010300/FUN_1002dca0): the player's subtree node with this raw OBJ ID.
    [[nodiscard]] std::optional<math::Vec3> player_node_position(std::int16_t raw_id) const;
    // FUN_100421a0 aim-ray origin of the latest update (THNG node + DAT_1018299c height).
    [[nodiscard]] std::optional<math::Vec3> player_aim_origin() const noexcept { return hud_aim_origin_; }
    // DAT_1018e95c: the reticle pick of the latest update (index | 0x200 mech, | 0x400 object).
    [[nodiscard]] std::uint16_t reticle_pick() const noexcept { return reticle_pick_; }
    // The movers' part spheres on the ray list (FUN_10026160), as the last update built them.
    [[nodiscard]] const std::vector<NativeStaticObstacle>& native_mover_parts() const noexcept { return native_mover_parts_; }
    [[nodiscard]] const std::vector<NativeStaticObstacle>& native_static_obstacles() const noexcept { return native_static_obstacles_; }
    // Whether the latest update's aim ray hit a mech or object (the pick above is kept otherwise).
    [[nodiscard]] bool reticle_hit() const noexcept { return reticle_hit_; }
    const NativeOverlayState& native_overlays() const noexcept { return native_overlays_; }
    // Service camera/menu sounds even while a single-player overlay pauses physics.
    void present_native_audio();
    // FUN_10009f10: single player pauses the timer while overlay 4 is open.
    [[nodiscard]] bool native_paused() const noexcept { return !network() && (paused_ || native_overlay_status(native_overlays_, 4) != 0); }
    // PAUSE_GAME's paused picture (FUN_10034f70 draws while DAT_1017f108 and DAT_1017f10c).
    [[nodiscard]] std::int32_t autopilot() const noexcept { return autopilot_; } // Mover +0xbc.
    [[nodiscard]] bool pause_picture() const noexcept { return paused_ && pause_requested_; }
    // Apply the menu's ABORT MISSION / FLEE TO WINDOWS result (0x10061930 / 0x10061990).
    NativeMenuAction apply_menu_action();
    [[nodiscard]] bool exit_requested() const noexcept { return exit_requested_; }
    // DAT_10184838 debug mode (command-line switch at 0x10037500): FREEEYE_VIEW and TRACK_NEXT/PREV.
    void set_native_debug(bool enabled) noexcept { native_debug_ = enabled; }
    // FUN_1002cde0 inputs for the player's subject pose (`eye`, FUN_1002d240) and this frame's clock.
    [[nodiscard]] NativeCameraInput native_camera_input(const NativeCameraPose& eye, std::int64_t elapsed) const;
    void update_native_camera(const NativeCameraPose& eye, std::int64_t elapsed);
    [[nodiscard]] std::optional<NativeCameraRecord> native_ordnance_camera() const;
    void track_latest_ordnance(); // FUN_10044130
    // FUN_1003b6f0 stream shared by damage, AI and the cockpit damage flicker.
    NativeRandomSequence& native_random() noexcept { return random_; }
    // DAT_1017ef94 native tick clock and DAT_1017ef9c ticks of the latest update.
    [[nodiscard]] std::uint32_t simulation_ticks() const noexcept { return simulation_ticks_; }
    [[nodiscard]] std::int32_t last_elapsed_ticks() const noexcept { return last_elapsed_ticks_; }
    // DAT_1017ef9c that step(delta_time) will use, for polling input before the step.
    [[nodiscard]] std::int32_t pending_elapsed_ticks(float delta_time) const noexcept {
        return static_cast<std::int32_t>(tick_remainder_ + static_cast<double>(delta_time) * kMovementTicksPerSecond);
    }
    // The player's control record (0x1008de00), shared with the camera (look, zoom, glance,
    // eyepoint and track values) and camera command resets; nullptr keeps the camera's own.
    void set_control_record(NativeControlRecord* record) noexcept { control_record_ = record; }

    // Builds a 2D HUD overlay state snapshot from current simulation telemetry
    HudOverlayState build_hud_state(
        const VfxFont* font = nullptr,
        const CockpitConfig* cockpit = nullptr,
        const HudDiagramConfig* diagram = nullptr) const;

    MechSimState& mutable_state() { return state_; }
    const MechSimState& state() const { return state_; }
    const MechLoadout& loadout() const { return loadout_; }
    const MechPhysics& physics() const { return physics_; }
    float maximum_forward_speed() const; // World units/second, derived from MEK and gravity
    const PlanetEnvironment& planet() const { return planet_; }
    MechHealthState& player_health() { return player_health_; }
    const MechHealthState& player_health() const { return player_health_; }

    InputDispatcher& input_dispatcher() { return input_; }
    MissionManager& mission_manager() { return mission_; }
    AiManager& ai_manager() { return ai_; }
    const AiManager& ai_manager() const { return ai_; }
    SceneTaskRunner& task_runner() { return tasks_; }
    const SceneTaskRunner& task_runner() const { return tasks_; }
    TerrainCollider& terrain_collider() { return terrain_collider_; }
    const TerrainCollider& terrain_collider() const { return terrain_collider_; }
    BuildingCollider& building_collider() { return building_collider_; }
    const BuildingCollider& building_collider() const { return building_collider_; }
    TargetingSystem& targeting_system() noexcept { return targeting_system_; }
    const TargetingSystem& targeting_system() const noexcept { return targeting_system_; }
    const std::vector<CombatProjectile>& combat_projectiles() const noexcept { return combat_projectiles_; }
    const std::vector<CombatHitEffect>& hit_effects() const noexcept { return hit_effects_; }
    // Native effect pool (FUN_10043430) and the FUN_100319f0 sounds it requested since the last step.
    const std::vector<NativeEffect>& native_effects() const noexcept { return native_effects_.active; }
    const NativeEffectPool& native_effect_pool() const noexcept { return native_effects_; }
    const std::vector<NativeSoundRequest>& native_effect_sounds() const noexcept { return native_effect_sounds_; }
    // Cockpit message / radio queue; displayed() is the separate HUD text.
    const NativeMessageQueue& cockpit_messages() const noexcept { return messages_; }
    void drop_queued_messages() { messages_.drop_pending(); } // FUN_10030550 as the game pauses.
    // FUN_1001c450 request from the latest player hit; the renderer applies it (milestone 6).
    const NativeCameraImpulse& hit_camera_impulse() const noexcept { return hit_camera_impulse_; }
    // Native attack controller state, aligned with ai_manager().units().
    const std::vector<NativeNpcCombatState>& npc_combat_states() const noexcept { return npc_combat_states_; }
    // Native MTBL orders and AI world; empty unless bound from a mission scene.
    const NativeOrderSystem& native_orders() const noexcept { return native_orders_; }
    NativeOrderSystem& mutable_native_orders() noexcept { return native_orders_; }
    // FUN_10021d20 in power state 2: the turret's twist and pitch ramp targets from the
    // control record (no hull motion, no jets).
    static void turret_controls(NpcMechUnit& unit, const NativeAiControls& controls);
    const NativeAiWorld& native_ai() const noexcept { return native_ai_; }
    const std::vector<std::vector<NativeNpcWeaponSlot>>& npc_weapon_slots() const noexcept { return npc_weapon_slots_; }
    // The renderer's draws of a frame (CockpitRenderOptions::drawn_levels): the kind-2/7
    // obstacles collide with the levels drawn last, as the polygon ray reads node +0x20.
    void record_drawn_levels(std::span<const std::pair<std::int32_t, std::size_t>> drawn);
    bool native_ai_bound() const noexcept { return native_ai_bound_; }
    // FUN_100422a0 muzzle of an AI unit weapon slot from its own model POFO joint.
    // DAT_10180c2c after the last designation request: 0 none, 1 designated, 2 too far, 3 already.
    std::int32_t designation_message() const noexcept { return designation_message_; }
    math::Vec3 npc_weapon_muzzle(std::size_t unit, std::size_t slot);
    // Mover ID of an AI unit index (GPS order), or -1.
    [[nodiscard]] std::span<const NativeNpcWeaponSlot> npc_weapon_slots(std::size_t unit) const noexcept {
        return unit < npc_weapon_slots_.size() ? std::span<const NativeNpcWeaponSlot>(npc_weapon_slots_[unit])
                                               : std::span<const NativeNpcWeaponSlot>{};
    }
    std::int32_t npc_mover_id(std::size_t unit) const noexcept {
        return unit < unit_mover_.size() ? unit_mover_[unit] : -1;
    }

private:
    MechLoadout loadout_;
    MechPhysics physics_;
    PlanetEnvironment planet_;
    ViewportView view_;
    ClimateEnvironment climate_;

    MechSimState state_;
    MechHealthState player_health_;
    InputDispatcher input_;
    MissionManager mission_;
    AiManager ai_;
    SceneTaskRunner tasks_;
    TerrainCollider terrain_collider_;
    BuildingCollider building_collider_;
    TargetingSystem targeting_system_;
    std::vector<CombatProjectile> combat_projectiles_;
    std::uint64_t next_projectile_identity_{1}, last_projectile_identity_{}, tracked_projectile_identity_{};
    void register_projectile(CombatProjectile projectile);
    std::vector<CombatHitEffect> hit_effects_;
    std::vector<NativeWeaponCycle> weapon_cycles_;
    std::vector<TargetLockState> weapon_targets_;
    // Mover +0xac (FUN_10019460 starts at slot 0; slots follow MEK order), the
    // +0x10c bit 0 trigger latch and DAT_1018e960 group-fire mode.
    NativePlayerWeaponState player_weapons_;
    std::vector<std::int32_t> player_weapon_groups_; // Weapon record +0x0c by native slot, initially 0.
    // FUN_1001df90 rewrites the player's records into display order: native slot -> hardpoint.
    std::array<std::int32_t, 10> player_slot_hardpoint_{};
    std::int32_t player_slot_of(std::size_t hardpoint) const noexcept;
    NativeWeaponControls player_weapon_controls_;   // This update's trigger bytes.
    void trigger_native_weapons(const AnalogControlState& controls);
    // FUN_1003efc0's difficulty/ownership armor multipliers, applied once the mission's
    // alliances are known (bind_native_ai) and again when a record is rebuilt.
    void scale_player_armor();
    void scale_unit_armor(std::size_t unit_index);
    void nuke_mover(std::int32_t mover);                        // FUN_10044750
    void request_unit_power(std::int32_t mover, bool shutdown); // FUN_10013c20's +0xa0 writes.
    std::vector<CommandId> pending_target_commands_; // Target bytes for FUN_1001a530.
    std::int8_t pending_add_to_group_{-1}; // FUN_10041ba0 from ADD_WEAPON_TO_GROUP_n with a record bound.
    // FUN_10042060 aim state: object +0x98/+0xa8 per mover and the player's DAT_1018e95c pick.
    NativeConvergence player_convergence_;
    NativeHudState native_hud_;
    NativeGameConfig game_config_{native_game_config({}, 0)};
    NativeNetFlow net_flow_;
    NativeNetScore net_score_;
    NativeHudText hud_text_;
    std::size_t shown_messages_{}; // NativeMessageQueue history entries already sent to FUN_10002c00.
    void show_message_text(); // FUN_10030230 text-only: FUN_10002c00(text, 0, 0x712, 0x32).
    std::array<NativeHudInput::Mech, 8> net_mechs_{};
    std::int32_t net_mech_count_{};
    std::int32_t net_role_{};
    std::int32_t net_player_slot_{};
    MechLoadout spawn_loadout_;       // FUN_1003efc0 rebuilds the records from the MEK.
    std::array<float, 4> spawn_pose_{}; // GPS start x, y, z and heading.
    NativeOverlayState native_overlays_; // FUN_10062a50 overlay records (overlay 4: MAIN_MENU).
    bool native_debug_{};                // DAT_10184838
    bool exit_requested_{};              // DAT_10195ae0 (FLEE TO WINDOWS)
    float hud_frame_heat_{};      // Player +0x94 of the latest update (including shot heat).
    float hud_cooling_{};         // Player +0x9c of the latest update.
    float frame_shot_heat_{};     // FUN_10040ff0 catalog +0x34 heat added this update.
    bool hud_reverse_{};          // Control +0x2f.
    std::optional<math::Vec3> hud_aim_origin_; // FUN_100421a0 origin of the latest update.
    float hud_throttle_{};        // Control +0x08 magnitude, 1.0 full (native 1/64).
    std::array<std::array<float, 2>, 8> hud_zone_initial_{}; // DAT_10071388 (FUN_1001b5c0).
    std::vector<NativeConvergence> npc_convergence_;
    std::uint16_t reticle_pick_{};
    bool reticle_hit_{};
    // BTHG pool by catalog +0x00 kind: slot counts and first-model radii (FUN_10028d20).
    std::array<std::int32_t, 32> projectile_slots_{};
    std::array<float, 32> projectile_radius_{};
    bool native_projectile_pool_{};
    // FUN_100421a0 + FUN_10010940 to 150000 units; returns a mech/GT hit distance.
    std::optional<float> native_aim_hit(const math::Vec3& origin, const math::Vec3& direction,
        std::int32_t self, std::uint16_t* picked) const;
    // FUN_10041510 pool search and FUN_10042130 / FUN_10042310 emission.
    bool native_pool_free(std::size_t kind) const;
    // FUN_100421a0 adds *DAT_1018299c, which FUN_1001e3c0 points at the PLAYER's mover
    // +0xd0 (MGDF +4), to every mover's aim-ray origin.
    float aim_height_offset() const noexcept {
        return player_model_.objects.empty() ? 0.0f : static_cast<float>(physics_.max_forward_speed);
    }
    bool emit_native_projectile(const WeaponDef& def, const WeaponHardpoint& hp, std::int32_t shooter,
        const math::Vec3& mount, const math::Vec3& aim_origin, const math::Vec3& aim_direction,
        std::int32_t convergence, std::int32_t age_ticks, const TargetLockState& target);
    void update_native_player_target();
    void arm_player_weapon(std::size_t index, const WeaponDef& weapon);
    // FUN_10026160 posed mech-part spheres for every mover, newest-registered first.
    std::vector<NativeStaticObstacle> native_mover_parts_;
    std::string player_formation_, other_formation_;
    float pending_victim_heat_{};          // Player mover +0x94 from projectile hits.
    std::vector<NativeObjectSphere> heat_sources_; // Class 0x10 world objects (FUN_100445a0).
    // DAT_1011a8f0: 128 records of detached parts (FUN_10015820), 16 hit points each, removed
    // 0xe24 ticks after detaching (FUN_100159c0) or when shot apart (FUN_10015ad0).
    struct NativeChunk {
        bool active{};
        std::int32_t object_id{-1};   // The bound-scene object, now class 0x50 at the world root.
        math::Vec3 local_center{};
        float radius{};
        float hit_points{16.0f};      // +0xc: 0x41800000
        std::int64_t created{};       // +0x8
        int debris{-1};               // Its physical slot in the effect pool's debris table.
    };
    std::array<NativeChunk, 128> chunks_{};
    // FUN_10035940's codes and the state they toggle.
    NativeCheatMatcher cheats_;
    bool infinite_jump_fuel_{};    // DAT_101808c8 (FUN_1001a530 skips the player's burn)
    bool forward_rear_view_{};     // DAT_1011cad0 (FUN_10011c80)
    bool time_compression_key_{};  // DAT_1018483c: CRACK_MODE works
    bool time_compression_{};      // DAT_1017efac: the clock's elapsed x 8 (FUN_10008810)
    bool time_expansion_{};        // DAT_1017efb0: the clock's elapsed / 4
    bool bounding_spheres_{};      // DAT_10180b80: zone outlines in the paperdoll
    bool xray_{};                  // DAT_1018251c = 2
    bool image_dump_requested_{};  // DUMP_GIF, until the frame is taken.
    // FUN_10044750 / FUN_10044860: the expanding blast (radius DAT_10072c70 up to DAT_10072c6c).
    struct NativeNuke { std::int32_t remaining{}; math::Vec3 center{}; float radius{}, max_radius{}; } nuke_;
    void apply_cheat(NativeCheat cheat);
    void advance_nuke(std::int32_t elapsed_ticks); // FUN_10044860
    std::optional<PaletteFlash> palette_flash_;
    std::optional<math::Vec3> light_object_previous_, light_object_current_;
    bool damage_flash_pending_{};      // DAT_10181060
    std::int32_t damage_flash_count_{}; // DAT_101810dc
    // Raw ids of mover parts no longer on their mover: {owner (-1 player, else unit), raw id}.
    std::vector<std::pair<std::int32_t, std::int16_t>> detached_parts_;
    float thermal_heat_last_{};            // Heat after the previous FUN_10016360 (its fVar4 sign).
    std::vector<float> npc_victim_heat_;   // Per AI unit, consumed by its next heat update.
    void rebuild_native_mover_parts();
    std::int32_t part_owner_player() const noexcept;
    std::int32_t part_owner_npc(std::size_t unit) const noexcept;
    // FUN_100427b0 dispatch for one integration step; false when nothing was hit.
    bool native_projectile_hit(CombatProjectile& proj, math::Vec3 from, math::Vec3 to);
    // FUN_10043310 / FUN_10043430 effect pool and the sounds it requested.
    NativeEffectPool native_effects_;
    std::vector<NativeSoundRequest> native_effect_sounds_;
    NativeSoundRuntime* sound_runtime_{};
    NativeSoundListener sound_listener_;
    std::vector<NativeSoundRequest> pending_sounds_, sound_requests_;
    std::vector<NativeSoundEmitter> sound_emitters_;
    std::vector<std::uint32_t> sound_emitter_due_; // Each emitter task's due tick (FUN_10008c10).
    // Each TSK type 1 task's due tick and its face count (-1 until its first run), in task order.
    struct FaceCycle { std::uint32_t due{}; std::int32_t count{-1}; };
    std::vector<FaceCycle> face_cycles_;
    std::optional<std::int64_t> track_warning_tick_; // DAT_1008e040
    std::int32_t power_sound_phase_{}; // DAT_101810d0
    bool lock_tone_played_{};          // DAT_101810d4: MECXLOCK once per lock
    bool seek_tone_played_{};          // DAT_101810d8: MECBYHLX once per acquisition
    // The player's mover +0x14 & 0x2000: set as FUN_1001a530's power case 1 reaches 2, cleared by
    // cases 0 and 4. FUN_1000a3b0's nav marking and FUN_10036440's display clicks read it.
    bool player_powered_{};
    void display_click(); // FUN_10031960(0xdc, 100, 0x40, k, 0x32) once the player has powered up.
    bool mission_power_up_{};
    bool ai_pilot_{};
    NativeMissionStats mission_stats_{};
    // A damage attacker (-1 the player, else a unit index) as a mover index, or -1.
    [[nodiscard]] std::int32_t attacker_mover(std::int32_t attacker) const noexcept;
    // FUN_10016690's statistics for a new destruction (movers, native AI bound only).
    void record_mover_destroyed(std::int32_t victim, std::int32_t killer, bool aborted);
    bool player_blocked_{}; // Mover +0xa4 for the AI pilot.
    std::int32_t player_contact_mover_{-1}; // Object +0x7c: the mover hit this update, else -1.
    bool ai_pilot_pulse_{};
    std::uint32_t ai_pilot_detour_until_{}; // Pilot walk: turn away from an obstacle until this tick.
    std::uint32_t ai_pilot_reverse_until_{}; // Pilot walk: back away before the detour turn.
    int ai_pilot_detours_{};                 // Pilot walk: alternates the detour's turn direction.
    AnalogControlState ai_pilot_controls(const AnalogControlState& manual);
    // FUN_1001a530's autopilot (+0xbc) and FUN_10016010 for the player.
    AnalogControlState autopilot_controls(const AnalogControlState& manual);
    std::int32_t autopilot_{};          // Mover +0xbc.
    bool autopilot_avoiding_{};         // +0x184 (+0x180 is the player mover's autopilot_throttle)
    bool punch_in_heading_{};           // DAT_1018105c
    bool autopilot_toggle_requested_{};
    void step_controls(float delta_time, const AnalogControlState& controls);
    std::size_t notified_damage_events_{}, notified_hud_events_{};
    // The FUN_10031a50 draw belongs to the request, not to playback: it is taken here, in
    // request order, whether or not a sound runtime is attached (native_sound_draws_rate).
    void queue_sound(const NativeSoundRequest& request);
    // The player's mover +0xf4..+0xfc: this update's velocity in world units per tick.
    [[nodiscard]] math::Vec3 player_native_velocity() const noexcept {
        return {state_.ground_velocity.x / kMovementTicksPerSecond, state_.vertical_velocity / kMovementTicksPerSecond,
                state_.ground_velocity.z / kMovementTicksPerSecond};
    }
    void queue_lock_warning(const NativeNpcCombatState& state);
    void place_teams_at_drop_navs(const Scene& scene, std::int32_t player_gps);
    void queue_jet_sound(bool player, std::int32_t fuel, std::int32_t elapsed, math::Vec3 position);
    void process_native_notifications();
    void dispatch_native_sounds();
    void update_sound_emitters();
    void update_face_cycles();
    std::int32_t last_elapsed_ticks_{};
    NativeControlRecord* control_record_{};
    NativeCameraImpulse hit_camera_impulse_; // Latest FUN_1001c450 request from a player hit.
    NativeMessageQueue messages_;           // FUN_1002ff40 cockpit messages and lance radio.
    std::size_t reported_order_events_{};
    void report_npc_destroyed(std::size_t unit);
    void spawn_native_hit_effects(std::uint32_t flags, math::Vec3 at, math::Vec3 back, std::int32_t shooter);
    void apply_native_effect_areas();
    Scene player_model_;
    Scene player_wreck_;
    std::int32_t player_scene_root_{-1}; // The player's GPS subtree in the bound world scene.
    bool player_wreck_shown_{};
    bool player_shattered_{};                          // The player's mover +0x10d bit 0.
    std::vector<SceneObject> player_shatter_snapshot_; // Its subtree before it flew apart.
    // `wreck` is native_wreck_scene: FUN_100260a0's variant-1 parts of a destroyed mover.
    // `gait` holds the model's FUN_1000e5b0 TSK:3 tasks (unbound without a master).
    // `wreck_shown` records that the world scene's subtree has taken the wreck parts.
    struct NpcModel {
        Scene scene; std::optional<Animation> animation; Scene wreck; NativeGaitRuntime gait;
        bool wreck_shown{};
    };
    void show_scene_wrecks();
    std::vector<NpcModel> npc_models_; // Per AI unit: its own BWD for POFO mounts.
    std::optional<Animation> player_animation_;
    std::vector<NativeStaticObstacle> native_static_obstacles_;
    // Per GT record, its intact chunk's entry in native_static_obstacles_ (-1 for none).
    std::vector<std::int32_t> ground_target_obstacles_;
    std::vector<std::int32_t> ground_target_scene_objects_; // Per GT record, its intact object's scene index.
    // FUN_10029b30's last draw of each object: its level's first mesh (node +0x20).
    std::unordered_map<std::int32_t, std::size_t> drawn_levels_;
    std::unordered_map<std::int32_t, std::size_t> obstacle_by_object_; // Object id -> native_static_obstacles_.
    std::int32_t collision_self_id_{};
    // FUN_100196a0 0x10019eba..0x1001a186 for the player (-1) or an NPC unit's contact.
    void contact_effects(std::int32_t unit_index, const NpcMechUnit::Contact& contact);
    void apply_collision_effects(std::int32_t unit_index, const NativePhysicsEffectResult& effects);
    bool collision_sound_latch_{};    // DAT_10071338: one collision sound per player contact.
    std::uint16_t net_fired_{};       // DAT_1008d4b0
    std::uint16_t net_jet_flags_{};   // "DA" +7 bits 0x20..0x200 of this update
    std::optional<std::uint32_t> self_destruct_deadline_; // Power state 7's +0x8c (0x1001a5f5)
    std::vector<std::pair<std::int32_t, std::array<std::int32_t, 6>>> pending_collision_packets_;
    std::array<std::int32_t, 8> remote_units_{-1, -1, -1, -1, -1, -1, -1, -1};
    std::array<std::int32_t, 8> remote_ticks_{}; // DAT_1008df80: the newest applied "DA" tick.
    std::vector<NativeMoverCollisionPeer> collision_peers_;
    Scene* bound_scene_{nullptr};
    ThermalDifficulty thermal_difficulty_{ThermalDifficulty::Normal};
    ThermalPowerState thermal_power_;
    NativeRandomSequence random_;
    NativeLegCenterState leg_center_;
    NativeGaitRuntime gait_;
    std::int32_t gait_transition_previous_{-2}; // DAT_1013bbc0[player], FUN_1000ba70.
    std::vector<NativeMoverSoundRequest> mover_sound_requests_;
    NativeMascState masc_;
    NativeDamageState native_damage_;
    NativeDamageContext damage_context_;
    bool image_enhancement_{};
    std::vector<NativeDamageEvent> damage_events_;
    float cooling_damage_delta_{};
    float speed_response_seconds_{0.2f};
    bool masc_toggle_requested_{};
    bool jettison_requested_{};
    bool pause_requested_{}, paused_{}; // DAT_1017f10c, DAT_1017f108
    void update_pause(std::uint16_t key);
    bool masc_malfunction_enabled_{true};
    bool manual_collision_peers_{};
    bool override_requested_{};
    int night_vision_toggles_{};
    bool falling_damage_enabled_{true};
    std::array<std::uint8_t, 0x17> difficulty_config_{0, 0, 1, 1, 1, 1, 0, 0, 0, 1};
    double tick_remainder_{};
    std::uint32_t simulation_ticks_{};
    float yaw_rate_deg_{};
    float throttle_{};
    float throttle_target_{};
    float speed_target_{};
    float yaw_target_{};
    float torso_yaw_target_{};
    float torso_pitch_target_{};
    void sync_native_damage_input();
    void advance_weapon_cycles(std::int32_t elapsed_ticks);
    // `sound_flag` is FUN_10040ff0's shot-sound flag ([esp+0x14]); a round fired while it is set
    // takes it (the shot sound, and for the player the "WE" mark).
    void emit_weapon_shot(std::size_t hardpoint_index, std::int32_t age_ticks, bool& sound_flag);
    // `killer` is a mover index; -2 takes the unit-convention last attacker.
    void apply_native_damage_result(const NativeDamageResult& result, std::int32_t killer = -2, bool aborted = false);
    std::vector<NativeMoverCollisionPeer> npc_collision_peers() const;
    // Per-NPC FUN_1001a530 combat path: trigger, AI attack state, heat and lock.
    std::vector<NativeNpcCombatState> npc_combat_states_;
    std::vector<std::vector<NativeNpcWeaponSlot>> npc_weapon_slots_;
    std::vector<std::vector<bool>> npc_slot_locked_;
    NativeAiWorld native_ai_;
    NativeOrderSystem native_orders_;
    // HUD {name, designation contents} per mover, nav and object index (FUN_10021110).
    std::vector<std::array<std::string, 2>> hud_mover_text_, hud_nav_text_, hud_object_text_;
    std::vector<std::int32_t> unit_mover_;   // AI unit index -> mover ID.
    std::vector<std::int32_t> mover_unit_;   // Mover ID -> AI unit index, -1 otherwise.
    std::vector<std::vector<std::uint32_t>> npc_shot_target_; // Native +0xdc copied when a slot arms.
    bool native_ai_bound_{};
    bool designate_requested_{};           // Player control +0x3a, consumed by FUN_1001d840.
    std::int32_t designation_message_{};   // DAT_10180c2c
    void bind_native_ai(const Scene& scene, std::int32_t player_gps);
    void sync_native_ai();
    NativeAiRayHit native_ai_ray(const math::Vec3& from, const math::Vec3& to, std::int32_t self) const;
    void apply_npc_controls(NpcMechUnit& unit, NativeNpcCombatState& state, const NativeAiControls& controls,
        float dt, NativeGaitRuntime* gait, std::size_t unit_index);
    // FUN_100221f0 in power state 2: a door's position ramps aim at the navpoint of its
    // team's current order (type 0x100 with a navpoint target).
    void door_controls(NpcMechUnit& unit, std::int32_t team, std::int32_t elapsed_ticks);
    // FUN_1000bb10 for a mover without a power-state-2 controller step: the request
    // is replaced by FUN_1000bac0's neutral one and the footstep is still consumed.
    void npc_gait_controller(std::size_t unit_index, bool reverse, bool powered);
    void reset_npc_combat();
    void advance_npc_combat(std::int32_t elapsed_ticks);
    void apply_environment_heat(std::int32_t elapsed_ticks); // FUN_100445a0
    // FUN_100104d0 for the events' detached zones, then FUN_10010460 for a hit's damage level.
    void detach_zones(std::int32_t owner, std::span<const NativeDamageEvent> events,
        std::int16_t level_zone = -1, std::int32_t level = 0);
    void advance_chunks();                                          // FUN_100159c0
    void damage_chunk(std::size_t index, float damage);             // FUN_10015ad0
    // Detached parts as class-0x50 spheres, newest first (their collision registration order).
    [[nodiscard]] std::vector<NativeStaticObstacle> detached_part_spheres() const;
    // 0x1000c68a: a moving mover touching a detached part re-registers it (FUN_10015640), kicks
    // it with twice its velocity (FUN_10015d30) and plays 0xb5 at the part.
    void kick_detached_part(std::int32_t object_id, math::Vec3 mover_velocity);
    // FUN_10015940: the object's subtree becomes detached parts, children first.
    void detach_subtree(std::int32_t object_id, std::int32_t owner, bool vanish_unlocated);
    // FUN_1000cc40 on the wreck of `unit` (-1 the player): its whole model flies apart, mover
    // +0x10d bit 0 is set and sound 0xb5 plays at it. False when the network gate refuses it or
    // it already flew apart.
    bool shatter_wreck(std::int32_t unit);
    // FUN_100254e0 after a GT dies (FUN_10025460): GTs placed under it are destroyed too
    // (FUN_10025350, no scoring), and its rubble's children load: a flag-0x8000 piece flies
    // apart (FUN_10015940 with FUN_10025a80) and its record is freed (FUN_10025a10), or it is
    // not loaded at all without explosion chunks or a free slot (FUN_10025620).
    void ground_target_destroyed(std::int32_t intact_object_id);
    static constexpr std::int32_t kGroundTargetPartOwner = -0x10000; // No mover owns these parts.
    void pause_unloaded_chunk_tasks(); // FUN_10025260 skips the task lists of hidden chunks.
    void remove_chunk(std::size_t index);                           // FUN_10015990 / FUN_10015e60
    void rebuild_static_obstacles(); // The world's obstacles, less the detached parts.
    void index_ground_target_obstacles(); // ground_target_obstacles_ and the GT records' positions.
    void apply_drawn_levels(); // drawn_levels_ onto the kind-2/7 obstacles.
    void emit_npc_shot(std::size_t unit_index, std::size_t slot_index, float& incoming_heat, std::int32_t age_ticks,
        bool& sound_flag);
    void sync_npc_scene_transforms();
};

} // namespace mech2
