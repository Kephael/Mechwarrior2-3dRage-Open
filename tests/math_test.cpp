#include "mech2/math.hpp"
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using mech2::math::Vec3;
using mech2::math::Transform;
using mech2::math::make_transform;
void check(bool ok,const char* message) {if(!ok)throw std::runtime_error(message);}
void near(float actual,float expected,float tolerance=2e-5F) {
    check(std::isfinite(actual)&&std::abs(actual-expected)<=tolerance,"transform numerical mismatch");
}
void near(Vec3 actual,Vec3 expected,float tolerance=2e-5F) {
    near(actual.x,expected.x,tolerance);near(actual.y,expected.y,tolerance);near(actual.z,expected.z,tolerance);
}
// Independent coordinate rotations verify order without reusing matrix formulas.
Vec3 reference(Vec3 angles,Vec3 point) {
    constexpr double radians=0.017453292519943295;
    double x=point.x,y=point.y,z=point.z;
    double c=std::cos(double(angles.z)*radians),s=std::sin(double(angles.z)*radians);
    const double xz=c*x-s*y; y=s*x+c*y;x=xz;
    c=std::cos(double(angles.x)*radians);s=std::sin(double(angles.x)*radians);
    const double yx=c*y-s*z;z=s*y+c*z;y=yx;
    c=std::cos(double(angles.y)*radians);s=std::sin(double(angles.y)*radians);
    const double xy=c*x+s*z;z=-s*x+c*z;x=xy;
    return {static_cast<float>(x),static_cast<float>(y),static_cast<float>(z)};
}
void orthogonal(const Transform& t) {
    const auto& r=t.rotation;
    for(std::size_t i=0;i<3;++i) for(std::size_t j=0;j<3;++j)
        near(r[i*3]*r[j*3]+r[i*3+1]*r[j*3+1]+r[i*3+2]*r[j*3+2],i==j?1.F:0.F,5e-6F);
    const float determinant=r[0]*(r[4]*r[8]-r[5]*r[7])-r[1]*(r[3]*r[8]-r[5]*r[6])+r[2]*(r[3]*r[7]-r[4]*r[6]);
    near(determinant,1.F,5e-6F);
}
}
int main() {
    try {
        near(make_transform({}).apply({1,2,3}),{1,2,3});
        near(make_transform({},{5,-7,11}).apply({1,2,3}),{6,-5,14});
        near(make_transform({90,0,0}).apply({0,1,0}),{0,0,1});
        near(make_transform({90,0,0}).apply({0,0,1}),{0,-1,0});
        near(make_transform({0,90,0}).apply({1,0,0}),{0,0,-1});
        near(make_transform({0,90,0}).apply({0,0,1}),{1,0,0});
        near(make_transform({0,0,90}).apply({1,0,0}),{0,1,0});
        near(make_transform({0,0,90}).apply({0,1,0}),{-1,0,0});
        const auto identity=make_transform({5e-8F,-5e-8F,5e-8F});
        check(identity.rotation==Transform{}.rotation,"small-angle identity branch");
        check(make_transform({1e-7F,0,0}).rotation[7]!=0,"strict epsilon comparison");
        check(make_transform({5e-8F,90,0}).rotation==make_transform({0,90,0}).rotation,"pure-axis threshold branch");
        check(make_transform({5e-8F,30,20}).rotation[5]!=0,"general path retains small angle");
        for(const Vec3 angles : {Vec3{30,45,60},Vec3{-27,113,225},Vec3{89.9F,-45,179},Vec3{180,270,-90}}) {
            const auto transform=make_transform(angles);
            orthogonal(transform);
            for(const Vec3 point:{Vec3{1,0,0},Vec3{0,1,0},Vec3{0,0,1},Vec3{3,-7,11}})
                near(transform.apply(point),reference(angles,point));
        }
        const auto parent=make_transform({21,35,-71},{100,-20,37});
        const auto local=make_transform({-30,47,11},{15,7,-4});
        const auto combined=mech2::math::compose(parent,local);
        near(combined.apply({3,-7,11}),parent.apply(local.apply({3,-7,11})),4e-5F);
        near(combined.translation,parent.apply(local.translation));
        orthogonal(combined);
        bool rejected=false;
        try {make_transform({std::numeric_limits<float>::quiet_NaN(),0,0});}
        catch(const std::invalid_argument&) {rejected=true;}
        check(rejected,"nonfinite angle accepted");
        std::cout<<"Math tests passed\n";
    } catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
}
