// Binary protocol companion for tools/native_physics_probe.cpp.
#include "mech2/collision.hpp"
#include "mech2/native_metric.hpp"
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
        if (read != sizeof(request) || request.operation > 1 || request.flags > 0xffff ||
            (request.flags & 0xf0) == 0x50) return 3;
        mech2::math::Vec3 candidate{request.candidate[0], request.candidate[1], request.candidate[2]};
        mech2::math::Vec3 velocity{request.velocity[0], request.velocity[1], request.velocity[2]};
        mech2::math::Vec3 normal{};
        Response response{};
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
