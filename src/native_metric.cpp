#include "mech2/native_metric.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace mech2 {

float native_heading_degrees(float x, float z) noexcept {
    constexpr float epsilon=1.0e-7f;
    if(std::abs(x)<epsilon) return std::abs(z)<epsilon?45.0f:(std::signbit(z)?180.0f:0.0f);
    if(std::abs(z)<epsilon) return std::signbit(x)?-90.0f:90.0f;
    // The original constructs these values with x87 FPATAN and the same
    // decimal conversion constant. No game code or table bytes are embedded.
    static const auto table=[] {
        std::array<float,513> values{};
        for(std::size_t i=0;i<values.size();++i)
            values[i]=static_cast<float>(std::atan(static_cast<long double>(i)/512.0L)*57.29577957855229L);
        values.back()=45.0f;
        return values;
    }();
    const float a=std::abs(x),b=std::abs(z);
    float angle=45.0f;
    if(std::abs(a-b)>=epsilon) {
        const auto index=static_cast<std::size_t>(std::min(512.0L,
            static_cast<long double>(std::min(a,b))/std::max(a,b)*512.0L+0.5L));
        angle=a<b?table[index]:90.0f-table[index];
    }
    if(std::signbit(z)) angle=180.0f-angle;
    return std::signbit(x)?-angle:angle;
}

double native_approximate_length_unrounded(math::Vec3 vector) noexcept {
    float first = std::abs(vector.x);
    float second = std::abs(vector.y);
    float third = std::abs(vector.z);
    if (first < third) std::swap(first, third);
    if (first < second) std::swap(first, second);
    return ((static_cast<double>(first) * 4.0 + third) + second) * 0.25;
}

float native_approximate_length(math::Vec3 vector) noexcept {
    // The x87 helper retains wider intermediates and its callers store a float.
    return static_cast<float>(native_approximate_length_unrounded(vector));
}

} // namespace mech2
