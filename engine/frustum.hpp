#pragma once

// A view frustum made of 6 planes, used to cull chunks that cannot be seen.
//
// Convention: each plane stores a unit inward-facing normal and a distance
// d such that signed_distance(point) = dot(normal, point) + d is >= 0 for
// points inside the frustum side of the plane. An axis-aligned box is
// outside the frustum when even its most-inside corner (the p-vertex) is
// behind any plane.

#include <array>

#include "vec3.hpp"

namespace cubestead::engine {

struct FrustumPlane {
    Vec3 normal{};
    float distance = 0.0f;  // plane: dot(normal, p) + distance = 0

    [[nodiscard]] float distance_to_point(const Vec3& point) const noexcept {
        return dot(normal, point) + distance;
    }
};

class Frustum {
public:
    Frustum() = default;

    // Builds a perspective frustum from an orthonormal camera basis
    // (forward/right/up as in FreeCamera), vertical FOV in degrees, aspect
    // ratio (width / height), and near/far clip distances. Inputs are
    // clamped to sane ranges; the basis vectors are normalized defensively.
    [[nodiscard]] static Frustum from_camera(Vec3 position, Vec3 forward, Vec3 right,
                                             Vec3 up, float fov_degrees, float aspect,
                                             float near_plane, float far_plane);

    [[nodiscard]] bool intersects_aabb(const Vec3& min_corner,
                                       const Vec3& max_corner) const noexcept;

    [[nodiscard]] const std::array<FrustumPlane, 6>& planes() const noexcept {
        return planes_;
    }

private:
    explicit Frustum(const std::array<FrustumPlane, 6>& planes) noexcept
        : planes_(planes) {}

    std::array<FrustumPlane, 6> planes_{};
};

}  // namespace cubestead::engine
