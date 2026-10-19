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
#include "mech2/mover_collision.hpp"
#include "mech2/native_gait.hpp"
#include "mech2/native_damage.hpp"

#include "mech2/ai.hpp"
#include "mech2/combat.hpp"
#include "mech2/hud2d.hpp"

#include <vector>

namespace mech2 {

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
    void init_environment(PlanetEnvironment planet, ClimateEnvironment climate);
    void set_thermal_difficulty(ThermalDifficulty difficulty) { thermal_difficulty_ = difficulty; }
    void set_falling_damage_enabled(bool enabled) { falling_damage_enabled_ = enabled; }
    void bind_world_scene(Scene* scene);
    // Resolve GPS MEK/model references and bind actual NPC chassis geometry.
    // Also binds the first non-AI GPS placement as the player's spawn point.
    void bind_world_scene(Scene* scene, const Project& project);
    void bind_player_model(const Project& project, const Entry& model);

    // Advances the simulation by delta_time seconds
    void step(float delta_time, const AnalogControlState& controls);
    // Discrete control adapter; GAMEKEY hardware binding is milestone 7.
    void dispatch_command(CommandId command);
    const ThermalPowerState& power_state() const { return thermal_power_; }
    const NativeDamageState& damage_state() const { return native_damage_; }
    const NativeGaitRuntime& gait_state() const { return gait_; }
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

    // Triggers weapon firing for specified weapon group (1..5; 0 = primary/all)
    void fire_weapons(int group = 0);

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
    SoundManager& sound_manager() { return sound_; }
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

private:
    MechLoadout loadout_;
    MechPhysics physics_;
    PlanetEnvironment planet_;
    ClimateEnvironment climate_;

    MechSimState state_;
    MechHealthState player_health_;
    InputDispatcher input_;
    SoundManager sound_;
    MissionManager mission_;
    AiManager ai_;
    SceneTaskRunner tasks_;
    TerrainCollider terrain_collider_;
    BuildingCollider building_collider_;
    TargetingSystem targeting_system_;
    std::vector<CombatProjectile> combat_projectiles_;
    std::vector<CombatHitEffect> hit_effects_;
    std::vector<NativeStaticObstacle> native_static_obstacles_;
    std::int32_t collision_self_id_{};
    std::vector<NativeMoverCollisionPeer> collision_peers_;
    Scene* bound_scene_{nullptr};
    ThermalDifficulty thermal_difficulty_{ThermalDifficulty::Normal};
    ThermalPowerState thermal_power_;
    NativeRandomSequence random_;
    NativeLegCenterState leg_center_;
    NativeGaitRuntime gait_;
    NativeMascState masc_;
    NativeDamageState native_damage_;
    NativeDamageContext damage_context_;
    std::vector<NativeDamageEvent> damage_events_;
    float cooling_damage_delta_{};
    float speed_response_seconds_{0.2f};
    bool masc_toggle_requested_{};
    bool masc_malfunction_enabled_{true};
    bool manual_collision_peers_{};
    bool override_requested_{};
    bool falling_damage_enabled_{true};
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
    void apply_native_damage_result(const NativeDamageResult& result);
    std::vector<NativeMoverCollisionPeer> npc_collision_peers() const;
};

} // namespace mech2
