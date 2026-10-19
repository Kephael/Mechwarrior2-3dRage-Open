#include "mech2/native_metric.hpp"

#include <algorithm>
#include <cmath>

namespace mech2 {

float native_approximate_length(math::Vec3 vector) noexcept {
    float first = std::abs(vector.x);
    float second = std::abs(vector.y);
    float third = std::abs(vector.z);
    if (first < third) std::swap(first, third);
    if (first < second) std::swap(first, second);
    // The x87 helper retains wider intermediates and its callers store a float.
    return static_cast<float>(((static_cast<double>(first) * 4.0 + third) + second) * 0.25);
}

} // namespace mech2
