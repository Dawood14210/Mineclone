#pragma once

// Minimal 3D vector used by the platform-independent engine code.
// We deliberately do not use raylib's Vector3 here so the engine maths (and
// its unit tests) can build and run on headless machines. The game layer
// converts Vec3 to raylib types at the boundary.

#include <cmath>

namespace cubestead::engine {

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    constexpr Vec3& operator+=(const Vec3& other) noexcept {
        x += other.x;
        y += other.y;
        z += other.z;
        return *this;
    }

    constexpr Vec3& operator-=(const Vec3& other) noexcept {
        x -= other.x;
        y -= other.y;
        z -= other.z;
        return *this;
    }

    constexpr Vec3& operator*=(float scale) noexcept {
        x *= scale;
        y *= scale;
        z *= scale;
        return *this;
    }
};

[[nodiscard]] constexpr Vec3 operator+(Vec3 lhs, const Vec3& rhs) noexcept {
    lhs += rhs;
    return lhs;
}

[[nodiscard]] constexpr Vec3 operator-(Vec3 lhs, const Vec3& rhs) noexcept {
    lhs -= rhs;
    return lhs;
}

[[nodiscard]] constexpr Vec3 operator*(Vec3 v, float scale) noexcept {
    v *= scale;
    return v;
}

[[nodiscard]] constexpr Vec3 operator*(float scale, Vec3 v) noexcept {
    v *= scale;
    return v;
}

[[nodiscard]] constexpr float dot(const Vec3& a, const Vec3& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

[[nodiscard]] constexpr Vec3 cross(const Vec3& a, const Vec3& b) noexcept {
    return Vec3{
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

[[nodiscard]] inline float length_squared(const Vec3& v) noexcept {
    return dot(v, v);
}

[[nodiscard]] inline float length(const Vec3& v) noexcept {
    return std::sqrt(length_squared(v));
}

// Returns the zero vector for a zero-length input instead of NaNs.
[[nodiscard]] inline Vec3 normalized(const Vec3& v) noexcept {
    const float len = length(v);
    if (len <= 0.0f) {
        return Vec3{};
    }
    return v * (1.0f / len);
}

}  // namespace cubestead::engine
