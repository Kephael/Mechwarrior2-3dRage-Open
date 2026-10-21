#pragma once

#include "mech2/combat.hpp"
#include <functional>

namespace mech2 {

struct NativeEffectSlot {
    std::int32_t type{-1};
    std::int32_t model_object_id{-1};
    std::int32_t light_id{-1};
    float model_radius{};
    math::Vec3 model_center{};
    bool model_available{};
    bool active{};
};

// FUN_10043430 / FUN_10043bc0 preserve and restore the native view words.
// +0x28 and +0x2a are retained raw, rather than guessing their user-facing names.
struct NativeEffectCamera {
    bool enabled{}; // PLNT payload +56 == 0.
    bool active{};
    bool light_transition_active{}; // FUN_1002ac70 keeps the owner alive while nonzero.
    bool restore_requested{};
    std::size_t selected_slot{256};
    math::Vec3 position{}, focus{}, saved_focus{};
    std::int16_t word28{}, word2a{64}, saved_word28{}, saved_word2a{};
    std::int32_t auxiliary{}, saved_auxiliary{}; // DAT_10182524.
};

struct NativeEffectLightEvent {
    std::int32_t light_id{-1};
    std::int32_t mode{}; // FUN_1002c3c0: 2 on spawn, 0 on expiry.
    std::int32_t timer{}; // FUN_1002c400: reset to zero.
};

struct NativeDebris {
    bool active{};
    std::size_t effect_slot{256};
    std::int32_t object_id{-1}; // A detached part (FUN_10015820) rather than an effect model.
    math::Vec3 velocity{}; // Native world units/tick.
    math::Vec3 angular_velocity{}; // Native degrees/tick.
    float acceleration_y{};
    math::Transform pose{};
    math::Vec3 model_center{};
    float model_radius{};
};

// FUN_10043bc0 extra flag emits these before lifetime subtraction. Consumers
// apply native approximate-radius checks in registry reverse order, 0x10043e30
// to mechs (zones1..8, head half; phase4 doubles), 0x10043fe0 to GT, 0x10015ee0
// to detached-object health. These do not imply an optical LOS test.
struct NativeEffectArea {
    math::Vec3 position{};
    float radius{};
    float damage{};
    std::int32_t shooter{-1};
    bool always_mechs{}; // FUN_10044860's blast reaches mechs whatever config +2 says.
};

struct NativeEffectPool {
    std::array<NativeEffectSlot,256> slots{};
    std::vector<NativeEffect> active;
    std::array<NativeDebris,128> debris{};
    NativeEffectCamera camera;
    std::vector<NativeEffectLightEvent> lights;
    std::vector<NativeEffectArea> areas;
    std::optional<math::Transform> pending_mount; // DAT_1018e99c / FUN_100422c0.
    float gravity{1.0f};
    bool allow_three_nearby{true}; // DAT_101829b4 == 1, otherwise first nearby suppresses.
};

// FUN_10015640 + FUN_100156f0 for a detached part: the slot already holding `object_id`, else
// the first free one, launched with the shared random velocity and spin. -1 when all 128 are
// taken. The slot's pose follows FUN_10015b00 until the part settles, when the slot frees.
int launch_object_debris(NativeEffectPool& pool, std::int32_t object_id, const math::Transform& pose,
    math::Vec3 model_center, float model_radius, NativeRandomSequence& random);

// FUN_10015d30 after its FUN_100156f0 relaunch: a push weaker than the random velocity first
// scales that velocity to twice the push's length, then the push is added.
void kick_debris(NativeDebris& debris, math::Vec3 impulse) noexcept;

// No synthetic fallback pools: capacities and model availability come from XPLO.
void bind_native_effect_pool(NativeEffectPool& pool, const Scene& scene);
std::vector<NativeEffectSpawn> native_spawn_effect(NativeEffectPool& pool,
    std::uint32_t flags, math::Vec3 at, math::Vec3 back, std::int32_t shooter,
    std::int32_t elapsed_ticks, NativeRandomSequence& random,
    math::Vec3 angles_degrees = {});
void advance_native_effects(NativeEffectPool& pool, std::int32_t elapsed_ticks,
    NativeRandomSequence& random, const TerrainCollider* terrain = nullptr);
// World geometry from the original XPLO model and child transforms. Does not
// synthesize a spark/explosion radius or substitute a generic billboard.
Scene native_effect_scene(const NativeEffectPool& pool, const Scene& source);

} // namespace mech2
