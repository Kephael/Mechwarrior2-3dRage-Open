#pragma once

#include "mech2/math.hpp"

namespace mech2 {

// FUN_1002f390: largest absolute component + one quarter of the other two.
// This is not Euclidean length and does not yield Euclidean unit normals.
float native_approximate_length(math::Vec3 vector) noexcept;

} // namespace mech2
