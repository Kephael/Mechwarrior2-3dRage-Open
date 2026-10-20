#pragma once

#include "mech2/math.hpp"

namespace mech2 {

// FUN_1002f390: largest absolute component + one quarter of the other two.
// This is not Euclidean length and does not yield Euclidean unit normals.
float native_approximate_length(math::Vec3 vector) noexcept;

// FUN_1002f180, table initialized by FUN_1002f010: atan2(x,z) in degrees,
// rounded to a 1/512 slope bin. Both near-zero components return 45 degrees.
float native_heading_degrees(float x, float z) noexcept;

} // namespace mech2
