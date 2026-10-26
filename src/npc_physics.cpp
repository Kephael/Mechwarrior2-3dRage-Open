#include "mech2/npc_physics.hpp"

#include "mech2/airborne.hpp"
#include "mech2/movement.hpp"
#include "mech2/vertical.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numbers>
#include <stdexcept>

namespace mech2 {
namespace {
using math::Vec3;
Vec3 add(Vec3 a,Vec3 b) {return {a.x+b.x,a.y+b.y,a.z+b.z};}
Vec3 sub(Vec3 a,Vec3 b) {return {a.x-b.x,a.y-b.y,a.z-b.z};}
NativeMoverCollisionPeer peer_snapshot(const NpcMechUnit& unit) {
    NativeMoverCollisionPeer peer;
    peer.object_id=static_cast<std::int32_t>(unit.unit_id);
    peer.registry_index=peer.object_id;
    peer.previous_contact_id=unit.previous_contact_id;
    peer.power_state=unit.damage.power_state;
    peer.radius=static_cast<float>(unit.physics.collision_radius);
    peer.position=unit.position;
    peer.proposed_velocity=unit.native_proposed_velocity;
    peer.present=unit.physics_bound && unit.damage.power_state!=5;
    peer.tonnage=static_cast<std::int32_t>(unit.loadout.tonnage);
    peer.mover_flags_10d=unit.shattered?1u:0u;
    return peer;
}
}

std::vector<NativeNpcPhysicsEvent> advance_native_npc_physics(
    std::span<NpcMechUnit> units,NativeMoverCollisionPeer player,
    std::span<const NativeStaticObstacle> obstacles,std::int32_t elapsed_ticks,
    float gravity_multiplier,NativeRandomSequence& random,bool falling_damage_enabled,
    std::span<const NativeStaticObstacle> detached_parts,
    std::vector<std::pair<std::int32_t,Vec3>>* kicks,
    float vertical_damping_denominator,float slope_threshold,
    const std::function<bool(std::int32_t)>& shatter) {
    if(elapsed_ticks<0) throw std::invalid_argument("negative NPC physics tick interval");
    const float gravity=native_vertical_gravity(gravity_multiplier);
    std::vector<NativeNpcPhysicsEvent> events;
    if(elapsed_ticks==0) return events;
    std::vector<NativeMoverCollisionPeer> peers;
    peers.reserve(units.size()+1); peers.push_back(player);
    for(const auto& unit:units) if(unit.physics_bound) peers.push_back(peer_snapshot(unit));
    std::sort(peers.begin(),peers.end(),[](const auto& a,const auto& b){return a.registry_index<b.registry_index;});
    std::vector<std::size_t> order;
    for(std::size_t i=0;i<units.size();++i) if(units[i].physics_bound) order.push_back(i);
    std::sort(order.begin(),order.end(),[&](auto a,auto b){return units[a].unit_id<units[b].unit_id;});
    const float dt=static_cast<float>(elapsed_ticks)/kMovementTicksPerSecond;
    // DAT_1017f788: the face normal the previous queries left, the player's reticle ray included.
    Vec3& scratch_normal=native_shared_face_normal();
    const auto shatter_wreck=[&](std::uint32_t id) {
        events.push_back({id,{NativeDamageEventKind::VisualEffectRequested,0,0,0,0,0x1000cc40u}});
        if(!shatter || !shatter(static_cast<std::int32_t>(id))) return;
        for(auto& peer:peers) if(peer.object_id==static_cast<std::int32_t>(id)) peer.mover_flags_10d|=1u;
    };
    for(const auto index:order) {
        auto& unit=units[index];
        unit.running_cleared=false;
        unit.contact={};
        // 0x100196fa: a network slot's mover (object +0x14 & 1) only refreshes its heading
        // sine and cosine (+0xbc/+0xb8); "DA" records place it.
        if(unit.remote_slot>=0) continue;
        // Turrets (FUN_10021cb0) and doors (FUN_10022130) have no ground physics; their
        // controllers pose them (Simulation::advance_npc_combat).
        if(unit.mover_class==3 || unit.mover_class==7) continue;
        if(unit.damage.power_state==5 || (unit.damage.power_state==4 && unit.grounded)) continue;
        if(unit.shattered) continue; // 0x100196d1: mover +0x10d bit 0.
        if(!unit.is_alive() && unit.damage.power_state!=4) continue;
        const auto start=unit.position;
        const float heading=unit.heading_deg*std::numbers::pi_v<float>/180.0f;
        const float sine=std::sin(heading),cosine=std::cos(heading);
        unit.current_speed=movement_response(unit.current_speed,unit.target_speed,dt,unit.speed_response_seconds);
        unit.smoothed_throttle=movement_response(unit.smoothed_throttle,unit.throttle_target,dt,kSpeedResponseSeconds);
        unit.yaw_rate=movement_response(unit.yaw_rate,unit.target_yaw_rate,dt,kYawResponseSeconds);
        unit.heading_deg=std::fmod(unit.heading_deg+unit.yaw_rate*dt,360.0f);
        if(unit.heading_deg<0) unit.heading_deg+=360;
        Vec3 displacement{};
        if(!native_uses_airborne_motion(unit.grounded,unit.jump_held,unit.damage.jump.fuel_ticks)) {
            const auto x=native_ground_axis(unit.native_velocity.x,
                sine*unit.current_speed/kMovementTicksPerSecond,elapsed_ticks);
            const auto z=native_ground_axis(unit.native_velocity.z,
                cosine*unit.current_speed/kMovementTicksPerSecond,elapsed_ticks);
            const auto y=native_vertical_axis(unit.native_velocity.y,
                std::abs(unit.native_velocity.y)<1e-7f?0.0f:-gravity,elapsed_ticks);
            unit.native_velocity={x.velocity,y.velocity,z.velocity};
            displacement={x.displacement,y.displacement,z.displacement};
        } else {
            NativeAirborneInput input;
            input.velocity=unit.native_velocity;input.gravity=gravity;
            input.heading_sine=sine;input.heading_cosine=cosine;
            input.speed_coefficient=unit.max_speed/kMovementTicksPerSecond*64.0f;
            input.jet_thrust=unit.damage.jump.vertical_acceleration;
            input.vertical_damping_denominator=vertical_damping_denominator;
            input.rudder=unit.rudder_raw;
            input.grounded=unit.grounded;input.jump_held=unit.jump_held;
            input.fuel_ticks=unit.damage.jump.fuel_ticks;
            input.jet_left=unit.jet_left;input.jet_right=unit.jet_right;
            input.jet_forward=unit.jet_forward;input.jet_backward=unit.jet_backward;
            input.operational=unit.damage.power_state==2;
            const auto motion=native_airborne_motion(input,elapsed_ticks);
            unit.native_velocity=motion.velocity;displacement=motion.displacement;
        }
        unit.position=add(start,displacement);
        unit.native_proposed_velocity=unit.native_velocity;
        unit.previous_contact_id=-1;
        bool mover_contact=false; // The latest resolve met a mover (FUN_1000c190), not an obstacle.
        const auto resolve=[&](Vec3 proposed) {
            const auto mover=native_mover_collision({static_cast<std::int32_t>(unit.unit_id),unit.damage.power_state,
                static_cast<float>(unit.physics.collision_radius),proposed,unit.native_proposed_velocity},peers);
            unit.native_proposed_velocity=mover.proposed_velocity;
            mover_contact=mover.kind==NativeMoverContactKind::Contact;
            if(mover.kind==NativeMoverContactKind::Contact) {
                unit.previous_contact_id=mover.peer_id;
                return NativeCollisionResult{true,mover.position,mover.response_velocity,mover.normal,mover.peer_id};
            }
            if(mover.kind==NativeMoverContactKind::State4Effect)
                shatter_wreck(static_cast<std::uint32_t>(mover.peer_id));
            if(unit.damage.power_state!=2 && unit.damage.power_state!=4)
                return NativeCollisionResult{false,proposed,unit.native_proposed_velocity,{0,0,0},-1};
            const auto part=native_detached_part_contact(proposed,
                static_cast<float>(unit.physics.collision_radius),detached_parts);
            if(part>=0 && kicks) kicks->push_back({part,unit.native_velocity});
            return native_static_collision(start,sub(proposed,start),unit.native_proposed_velocity,
                static_cast<float>(unit.physics.collision_radius),
                static_cast<float>(unit.physics.ground_clearance),obstacles,part<0);
        };
        auto collision=resolve(unit.position);
        const bool first_mover=mover_contact;
        // FUN_100196a0 sets +0xa4 on contact; a walkable normal with no vertical speed clears it.
        unit.blocked=collision.collided && !(collision.normal.y>0.707f && std::fabs(collision.velocity.y)<1.0e-3f);
        if(collision.collided) {
            const auto second=resolve(collision.position);
            if(second.collided) {
                if(native_contact_obstacle_differs(first_mover,collision.object_id,mover_contact,second.object_id))
                    collision.position=start;
                collision.velocity={collision.velocity.x*2,collision.velocity.y*2,collision.velocity.z*2};
                // DAT_1017f7a0..a8 hold the latest contact's normal (FUN_1000c190, FUN_1000c5d0
                // and FUN_10010a90 all write it); the velocity stays the first call's, doubled.
                collision.normal=second.normal;
            }
            // Object +0x7c is not restored: it names the last mover FUN_1000c190 met (0x1000be38).
            if(static const bool trace=std::getenv("MW2_COLLISION_TRACE")!=nullptr;trace)
                std::fprintf(stderr,"npc contact unit=%u start=(%.1f,%.1f,%.1f) proposed=(%.1f,%.1f,%.1f) pos=(%.1f,%.1f,%.1f) obj=%d n=(%.2f,%.2f,%.2f) v=(%.2f,%.2f,%.2f) second=%d/%d\n",
                    unit.unit_id,start.x,start.y,start.z,unit.position.x,unit.position.y,unit.position.z,
                    collision.position.x,collision.position.y,collision.position.z,collision.object_id,
                    collision.normal.x,collision.normal.y,collision.normal.z,collision.velocity.x,collision.velocity.y,
                    collision.velocity.z,second.collided?1:0,second.object_id);
            unit.position=collision.position;unit.native_velocity=collision.velocity;
            if(unit.damage.power_state==4) {
                // 0x10019ea4: FUN_1000cc40, then +0x78 = 1 and a return before the position is
                // committed (0x1001a350); the response velocity (+0xf4) is already stored.
                unit.position=start;
                unit.grounded=true;
                shatter_wreck(unit.unit_id);
                for(auto& peer:peers) if(peer.object_id==static_cast<std::int32_t>(unit.unit_id)) {
                    peer.position=unit.position;
                    peer.proposed_velocity=unit.native_proposed_velocity;
                    peer.power_state=unit.damage.power_state;
                }
                continue;
            }
        }
        const auto ground=native_ground_sample(unit.position.x,unit.position.z,unit.position.y,
            obstacles,{0,0,0},&scratch_normal);
        unit.ground_normal=ground.normal;
        // MW2_TRACE_GROUND: each selection with the normal it took, as the shim's "gnd" lines.
        if(static const bool trace=std::getenv("MW2_TRACE_GROUND")!=nullptr;trace)
            std::fprintf(stderr,"gnd unit=%u q=%.0f,%.0f,%.0f sel=%d,%d,%d scr=%d,%d,%d\n",unit.unit_id,unit.position.x,
                unit.position.y,unit.position.z,static_cast<int>(ground.normal.x*1000),static_cast<int>(ground.normal.y*1000),
                static_cast<int>(ground.normal.z*1000),static_cast<int>(scratch_normal.x*1000),
                static_cast<int>(scratch_normal.y*1000),static_cast<int>(scratch_normal.z*1000));
        if(collision.collided)
            // FUN_100196a0's local_60: the effects go to the last mover met in either call, else
            // to the first call's obstacle (local_50).
            unit.contact={true,unit.previous_contact_id!=-1,
                unit.previous_contact_id!=-1?unit.previous_contact_id:collision.object_id,collision.normal,unit.native_proposed_velocity,
                (unit.position.y-static_cast<float>(unit.physics.ground_clearance))-ground.ground_y};
        float contact_y=unit.position.y;
        if(collision.collided && native_ground_contact_kind(collision.normal.y,
            (unit.position.y-unit.physics.ground_clearance)-ground.ground_y,
            unit.previous_contact_id!=-1)==NativeGroundContactKind::StepSupport)
            contact_y=ground.ground_y+unit.physics.ground_clearance-1.0f;
        unit.landing_velocity=unit.native_velocity.y; // FUN_1001c3d0 tests the pre-contact speed.
        const auto contact=native_ground_contact(contact_y,unit.native_velocity.y,ground.ground_y,
            static_cast<float>(unit.physics.ground_clearance),falling_damage_enabled);
        // 0x1001a204..0x1001a221: a wreck landing faster than 5.38 units a tick (the unsigned
        // compare with 0xc0ac4ec0) calls FUN_1000cc40 and returns before the position is
        // committed, the snap and the falling damage. Object +0x78 is already set.
        if(contact.landed && unit.damage.power_state==4 &&
           unit.landing_velocity<std::bit_cast<float>(0xc0ac4ec0u)) {
            unit.position=start;
            unit.grounded=true;
            shatter_wreck(unit.unit_id);
            for(auto& peer:peers) if(peer.object_id==static_cast<std::int32_t>(unit.unit_id)) {
                peer.position=unit.position;
                peer.proposed_velocity=unit.native_proposed_velocity;
            }
            continue;
        }
        unit.position.y=contact.position_y;unit.native_velocity.y=contact.velocity;unit.grounded=contact.grounded;
        unit.airborne=contact.airborne;
        unit.running_cleared=contact.airborne; // Clears +0x80 bit 0 and sets bit 2.
        if(contact.damage_per_leg>0) {
            NativeDamageContext context;context.player=false;context.victim_id=static_cast<std::int32_t>(unit.unit_id);
            for(const std::uint16_t zone:{8,7}) {
                const auto result=native_apply_damage(unit.damage,zone,contact.damage_per_leg,random,context);
                for(const auto& event:result.events) events.push_back({unit.unit_id,event});
            }
            unit.health.read_native_health(unit.damage);
        }
        unit.current_speed+=native_terrain_slope_speed_adjustment(unit.ground_normal.x,unit.ground_normal.z,
            sine,cosine,gravity,elapsed_ticks,unit.grounded,slope_threshold)*kMovementTicksPerSecond;
        for(auto& peer:peers) if(peer.object_id==static_cast<std::int32_t>(unit.unit_id)) {
            peer.position=unit.position;
            peer.proposed_velocity=unit.native_proposed_velocity;
            peer.power_state=unit.damage.power_state;
        }
    }
    return events;
}

} // namespace mech2
