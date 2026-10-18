#pragma once
#include "mech2/audio.hpp"
#include "mech2/gameplay.hpp"
#include "mech2/input.hpp"
#include "mech2/mission.hpp"
#include "mech2/scene.hpp"
#include "mech2/terrain.hpp"
#include "mech2/weapons.hpp"

#include "mech2/ai.hpp"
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
    float current_speed{0.0f};   // Current forward/reverse speed (m/s)
    math::Vec3 ground_normal{0.0f, 1.0f, 0.0f}; // Current terrain surface normal

    // Heat management
    float current_heat{0.0f};
    float max_heat{30.0f};       // Shutdown threshold
    bool shutdown{false};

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
    void bind_world_scene(Scene* scene);

    // Advances the simulation by delta_time seconds
    void step(float delta_time, const AnalogControlState& controls);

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
    Scene* bound_scene_{nullptr};
};

} // namespace mech2

