#pragma once
#include "rme/math/Vec.hpp"
#include <cmath>

namespace rme {

struct Mat3 {
    float m[3][3]{};

    Vec3 mul(Vec3 v) const {
        return {
            m[0][0]*v.x + m[0][1]*v.y + m[0][2]*v.z,
            m[1][0]*v.x + m[1][1]*v.y + m[1][2]*v.z,
            m[2][0]*v.x + m[2][1]*v.y + m[2][2]*v.z
        };
    }

    Mat3 operator*(const Mat3& b) const {
        Mat3 r{};
        for (int i=0;i<3;i++)
            for (int j=0;j<3;j++)
                for (int k=0;k<3;k++)
                    r.m[i][j] += m[i][k] * b.m[k][j];
        return r;
    }
};

inline Mat3 rotationX(float a) {
    float c = std::cos(a), s = std::sin(a);
    return {{{1,0,0},{0,c,-s},{0,s,c}}};
}

inline Mat3 rotationY(float a) {
    float c = std::cos(a), s = std::sin(a);
    return {{{c,0,s},{0,1,0},{-s,0,c}}};
}

inline Mat3 rotationZ(float a) {
    float c = std::cos(a), s = std::sin(a);
    return {{{c,-s,0},{s,c,0},{0,0,1}}};
}

} // namespace rme
