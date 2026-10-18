#pragma once
#include "mech2/assets.hpp"
#include "mech2/math.hpp"

namespace mech2 {
struct SceneObject {
    std::int32_t id{},parent_id{};
    std::int16_t raw_id{},raw_parent_id{},type{},selector{};
    std::uint32_t flags{};
    std::uint16_t mesh_id{};
    std::string mesh_name;
    math::Vec3 scale{1,1,1};
    math::Transform local,world;
    // Original mesh bytes and parsed geometry borrow the Project's lifetime.
    std::vector<Mesh> meshes;
};
struct Scene {
    std::vector<SceneObject> objects;
    // At least one: resources with no REPR markers have one implicit view.
    std::size_t representation_count{1};
    std::vector<std::string> limitations;
};
// Static single-resource OBJ assembly. Includes/blocks and procedural transform
// commands are explicitly unsupported. Throws rather than omit their geometry.
Scene load_scene(const Project& project,const Entry& entry,std::size_t representation=0);
} // namespace mech2
