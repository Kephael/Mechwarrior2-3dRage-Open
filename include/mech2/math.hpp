#pragma once
#include <array>

namespace mech2::math {
struct Vec3 { float x{}, y{}, z{}; };
struct Transform {
    // Same row-major coefficient order as MW2.DLL's 48-byte affine matrix.
    std::array<float,9> rotation{1,0,0,0,1,0,0,0,1};
    Vec3 translation{};
    Vec3 apply(Vec3 point) const;
};
// Recovered mode 0 only. Angles are degrees, in the original x/y/z order.
Transform make_transform(Vec3 angles_degrees, Vec3 position = {});
// Maps local coordinates through local, then parent.
Transform compose(const Transform& parent, const Transform& local);
} // namespace mech2::math
