#pragma once

/**
 * @file math.hpp
 * @brief The 3D vector and rotation matrix the renderer is built on.
 *
 * Single precision throughout: coordinates are in angstroms and an image is
 * a few thousand pixels wide, so float is exact enough and halves the memory
 * the inner loops touch.
 */

#include <array>
#include <cmath>

namespace rna_render {

/** A point or direction in angstroms. */
struct Vec3 {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
};

[[nodiscard]] constexpr auto operator+(Vec3 a, Vec3 b) -> Vec3 {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
[[nodiscard]] constexpr auto operator-(Vec3 a, Vec3 b) -> Vec3 {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
[[nodiscard]] constexpr auto operator*(Vec3 a, float scale) -> Vec3 {
    return {a.x * scale, a.y * scale, a.z * scale};
}
[[nodiscard]] constexpr auto dot(Vec3 a, Vec3 b) -> float {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
[[nodiscard]] constexpr auto cross(Vec3 a, Vec3 b) -> Vec3 {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
            a.x * b.y - a.y * b.x};
}
[[nodiscard]] inline auto length(Vec3 a) -> float {
    return std::sqrt(dot(a, a));
}

/** Returns @p a scaled to unit length; a zero vector is returned unchanged. */
[[nodiscard]] inline auto normalized(Vec3 a) -> Vec3 {
    const float size = length(a);
    return size > 0.0F ? a * (1.0F / size) : a;
}

/** A rotation matrix, stored row by row. */
struct Mat3 {
    std::array<float, 9> m = {1, 0, 0, 0, 1, 0, 0, 0, 1};
};

[[nodiscard]] constexpr auto operator*(const Mat3& a, Vec3 v) -> Vec3 {
    return {a.m[0] * v.x + a.m[1] * v.y + a.m[2] * v.z,
            a.m[3] * v.x + a.m[4] * v.y + a.m[5] * v.z,
            a.m[6] * v.x + a.m[7] * v.y + a.m[8] * v.z};
}

[[nodiscard]] constexpr auto operator*(const Mat3& a, const Mat3& b) -> Mat3 {
    Mat3 product;
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            product.m[row * 3 + column] = a.m[row * 3] * b.m[column] +
                                          a.m[row * 3 + 1] * b.m[3 + column] +
                                          a.m[row * 3 + 2] * b.m[6 + column];
        }
    }
    return product;
}

/** Returns the inverse of a rotation, which is its transpose. */
[[nodiscard]] constexpr auto transposed(const Mat3& a) -> Mat3 {
    return {{a.m[0], a.m[3], a.m[6], a.m[1], a.m[4], a.m[7], a.m[2], a.m[5],
             a.m[8]}};
}

/**
 * Returns the rotation by @p radians about @p axis (Rodrigues' formula).
 *
 * @param axis    Rotation axis; need not be unit length, must not be zero.
 * @param radians Counter-clockwise angle looking down the axis.
 */
[[nodiscard]] inline auto rotation_about(Vec3 axis, float radians) -> Mat3 {
    const Vec3 u = normalized(axis);
    const float c = std::cos(radians);
    const float s = std::sin(radians);
    const float t = 1.0F - c;
    return {
        {t * u.x * u.x + c, t * u.x * u.y - s * u.z, t * u.x * u.z + s * u.y,
         t * u.x * u.y + s * u.z, t * u.y * u.y + c, t * u.y * u.z - s * u.x,
         t * u.x * u.z - s * u.y, t * u.y * u.z + s * u.x, t * u.z * u.z + c}};
}

}  // namespace rna_render
