// Binary protocol companion for tools/native_physics_probe.cpp.
#include "mech2/collision.hpp"
#include "mech2/native_metric.hpp"
#include "mech2/math.hpp"
#include "mech2/cockpit.hpp"
#include <array>
#include <cstdint>
#include <cstdio>

struct Request {
    std::uint32_t operation;
    float candidate[3], velocity[3], center[3];
    float mover_radius, obstacle_radius;
    std::uint32_t flags;
};
struct Response {
    std::uint32_t hit;
    float position[3], velocity[3], normal[3], length;
};
static_assert(sizeof(Request) == 52 && sizeof(Response) == 44);
int main() {
    Request request;
    while (true) {
        const auto read = std::fread(&request, 1, sizeof(request), stdin);
        if (read == 0 && std::feof(stdin)) return 0;
        if (read != sizeof(request) || request.operation > 5 || request.flags > 0xffff ||
            (request.flags & 0xf0) == 0x50) return 3;
        mech2::math::Vec3 candidate{request.candidate[0], request.candidate[1], request.candidate[2]};
        mech2::math::Vec3 velocity{request.velocity[0], request.velocity[1], request.velocity[2]};
        mech2::math::Vec3 normal{};
        Response response{};
        if (request.operation == 5) {
            response.length=mech2::native_heading_degrees(candidate.x,candidate.z);
            if(std::fwrite(&response,1,sizeof(response),stdout)!=sizeof(response)) return 3;
            continue;
        }
        if (request.operation == 4) {
            mech2::NativeStaticObstacle obstacle;
            obstacle.native_type=6;
            obstacle.owner=3;
            obstacle.center={request.center[0],request.center[1],request.center[2]};
            obstacle.radius=request.obstacle_radius;
            obstacle.flags=request.flags;
            const std::array obstacles{obstacle};
            const auto hit=mech2::native_world_ray(candidate,velocity,obstacles,
                static_cast<std::int32_t>(request.mover_radius));
            const auto delta=mech2::math::Vec3{velocity.x-candidate.x,velocity.y-candidate.y,velocity.z-candidate.z};
            const float length=mech2::native_approximate_length(delta);
            response.hit=hit.hit?1:0;
            auto point=velocity;
            if (hit.hit && length>0) {
                point={candidate.x+delta.x/length*hit.distance,candidate.y+delta.y/length*hit.distance,
                    candidate.z+delta.z/length*hit.distance};
                response.normal[0]=hit.normal.x;response.normal[1]=hit.normal.y;response.normal[2]=hit.normal.z;
                response.length=hit.distance;
            }
            response.position[0]=point.x;response.position[1]=point.y;response.position[2]=point.z;
            if (std::fwrite(&response,1,sizeof(response),stdout)!=sizeof(response)) return 3;
            continue;
        }
        if (request.operation == 3) {
            const float width=request.candidate[0], height=request.candidate[1];
            mech2::CockpitCamera camera;
            camera.set_projection_scale(request.candidate[2],request.velocity[0]);
            const float fx=camera.focal_length(width);
            const float hw=static_cast<float>(static_cast<int>(width)/2);
            const float hh=static_cast<float>(static_cast<int>(height)/2);
            const auto screen=camera.camera_to_screen({0,-10000,10000},width,height);
            if (!screen) return 3;
            const float fy=screen->y-hh;
            response.position[0]=fx;response.position[1]=fy;response.position[2]=fx*.5f+1;
            response.velocity[0]=hw;response.velocity[1]=hh;response.velocity[2]=hw;
            response.normal[0]=hh;response.normal[1]=fy/hh;response.normal[2]=fx/160;
            if (std::fwrite(&response, 1, sizeof(response), stdout) != sizeof(response)) return 3;
            continue;
        }
        if (request.operation == 2) {
            const auto matrix=mech2::math::make_transform(candidate).rotation;
            for (int i=0;i<3;++i) {
                response.position[i]=matrix[i];
                response.velocity[i]=matrix[i+3];
                response.normal[i]=matrix[i+6];
            }
            if (std::fwrite(&response, 1, sizeof(response), stdout) != sizeof(response)) return 3;
            continue;
        }
        response.length = mech2::native_approximate_length(candidate);
        if (request.operation == 1) {
            mech2::NativeStaticObstacle obstacle;
            obstacle.shape = mech2::NativeObstacleShape::Sphere;
            obstacle.center = {request.center[0], request.center[1], request.center[2]};
            obstacle.radius = request.obstacle_radius;
            obstacle.flags = request.flags;
            const std::array obstacles{obstacle};
            const auto result = mech2::native_static_collision(candidate, {}, velocity,
                request.mover_radius, 0, obstacles);
            response.hit = result.collided ? 1 : 0;
            candidate = result.position; velocity = result.velocity; normal = result.normal;
        }
        response.position[0] = candidate.x; response.position[1] = candidate.y; response.position[2] = candidate.z;
        response.velocity[0] = velocity.x; response.velocity[1] = velocity.y; response.velocity[2] = velocity.z;
        response.normal[0] = normal.x; response.normal[1] = normal.y; response.normal[2] = normal.z;
        if (std::fwrite(&response, 1, sizeof(response), stdout) != sizeof(response)) return 3;
    }
}
