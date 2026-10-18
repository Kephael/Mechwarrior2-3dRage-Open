#include "mech2/math.hpp"
#include <cmath>
#include <stdexcept>

namespace mech2::math {
namespace {
// Exact constants read at MW2.DLL VAs 0x1017b7c8 and 0x1017b7d0.
constexpr double radians_per_degree=0.017453292519943295;
constexpr float zero_threshold=1.0e-7F;
void finite(Vec3 value) {
    if(!std::isfinite(value.x)||!std::isfinite(value.y)||!std::isfinite(value.z))
        throw std::invalid_argument("nonfinite transform input");
}
}

Transform make_transform(Vec3 angles,Vec3 position) {
    finite(angles);finite(position);
    Transform result;result.translation=position;
    auto& r=result.rotation;
    const bool xzero=std::abs(angles.x)<zero_threshold;
    const bool yzero=std::abs(angles.y)<zero_threshold;
    const bool zzero=std::abs(angles.z)<zero_threshold;
    const double x=double(angles.x)*radians_per_degree;
    const double y=double(angles.y)*radians_per_degree;
    const double z=double(angles.z)*radians_per_degree;
    // 0x1002e1b5..0x1002e262 initializes identity and specializes pure axes.
    if(xzero&&yzero) {
        if(!zzero) {
            const auto c=static_cast<float>(std::cos(z)),s=static_cast<float>(std::sin(z));
            r[0]=r[4]=c;r[3]=s;r[1]=-s;
        }
    } else if(xzero&&zzero) {
        const auto c=static_cast<float>(std::cos(y)),s=static_cast<float>(std::sin(y));
        r[0]=r[8]=c;r[2]=s;r[6]=-s;
    } else if(yzero&&zzero) {
        const auto c=static_cast<float>(std::cos(x)),s=static_cast<float>(std::sin(x));
        r[4]=r[8]=c;r[7]=s;r[5]=-s;
    } else {
        const double cx=std::cos(x),cy=std::cos(y),cz=std::cos(z);
        const double sx=std::sin(x),sy=std::sin(y),sz=std::sin(z);
        // 0x1002e2e2..0x1002e346 stores columns 0 and 2 as floats first.
        const double sxsz=sx*sz;
        r[0]=static_cast<float>(cz*cy+sy*sxsz);
        r[3]=static_cast<float>(sz*cx);
        r[6]=static_cast<float>(sxsz*cy-cz*sy);
        r[2]=static_cast<float>(sy*cx);
        r[5]=static_cast<float>(-sx);
        r[8]=static_cast<float>(cy*cx);
        // 0x1002dd70, mode1: complete column1 = column2 cross column0.
        r[1]=static_cast<float>(double(r[5])*r[6]-double(r[3])*r[8]);
        r[4]=static_cast<float>(double(r[8])*r[0]-double(r[2])*r[6]);
        r[7]=static_cast<float>(double(r[2])*r[3]-double(r[0])*r[5]);
    }
    return result;
}

Vec3 Transform::apply(Vec3 point) const {
    // 0x1002dca0: dot products of rows, followed by translation.
    const auto& r=rotation;
    return {
        static_cast<float>((double(r[2])*point.z+double(r[1])*point.y)+double(r[0])*point.x+translation.x),
        static_cast<float>((double(r[5])*point.z+double(r[3])*point.x)+double(r[4])*point.y+translation.y),
        static_cast<float>((double(r[7])*point.y+double(r[6])*point.x)+double(r[8])*point.z+translation.z)
    };
}

Transform compose(const Transform& parent,const Transform& local) {
    // Matrix product 0x1002deb0, affine composition 0x1002e060.
    Transform result;
    for(std::size_t row=0;row<3;++row) for(std::size_t col=0;col<3;++col) {
        const auto& a=parent.rotation;const auto& b=local.rotation;
        result.rotation[row*3+col]=static_cast<float>(
            (double(a[row*3+2])*b[6+col]+double(a[row*3+1])*b[3+col])+double(a[row*3])*b[col]);
    }
    result.translation=parent.apply(local.translation);
    return result;
}
} // namespace mech2::math
