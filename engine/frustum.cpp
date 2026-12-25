#include "frustum.hpp"

#include <cmath>
#include <numbers>

namespace cubestead::engine {
namespace {

[[nodiscard]] float clamp_float(float value, float lo, float hi) noexcept {
    return value < lo ? lo : (value > hi ? hi : value);
}

[[nodiscard]] FrustumPlane plane_through(const Vec3& unit_normal,
                                         const Vec3& point) noexcept {
    return FrustumPlane{unit_normal, -dot(unit_normal, point)};
}

[[nodiscard]] float degrees_to_radians(float degrees) noexcept {
    return degrees * (std::numbers::pi_v<float> / 180.0f);
}

}  // namespace

Frustum Frustum::from_camera(Vec3 position, Vec3 forward, Vec3 right, Vec3 up,
                             float fov_degrees, float aspect, float near_plane,
                             float far_plane) {
    const Vec3 fwd = normalized(forward);
    const Vec3 right_n = normalized(right);
    const Vec3 up_n = normalized(up);

    const float fov = clamp_float(fov_degrees, 1.0f, 179.0f);
    const float safe_aspect = aspect > 0.0f ? aspect : 1.0f;
    const float near_dist = near_plane > 0.0f ? near_plane : 0.1f;
    const float far_dist = far_plane > near_dist ? far_plane : near_dist + 1.0f;

    const float half_v = degrees_to_radians(fov) * 0.5f;
    const float half_h = std::atan(std::tan(half_v) * safe_aspect);
    const float sin_h = std::sin(half_h);
    const float cos_h = std::cos(half_h);
    const float sin_v = std::sin(half_v);
    const float cos_v = std::cos(half_v);

    // Side plane normals point inwards (towards the frustum centre line),
    // i.e. perpendicular to the corresponding frustum edge direction.
    const Vec3 left_n = normalized(right_n * cos_h + fwd * sin_h);
    const Vec3 right_plane_n = normalized(fwd * sin_h - right_n * cos_h);
    const Vec3 bottom_n = normalized(up_n * cos_v + fwd * sin_v);
    const Vec3 top_n = normalized(fwd * sin_v - up_n * cos_v);

    const std::array<FrustumPlane, 6> planes = {{
        plane_through(left_n, position),
        plane_through(right_plane_n, position),
        plane_through(bottom_n, position),
        plane_through(top_n, position),
        plane_through(fwd, position + fwd * near_dist),          // near
        plane_through(fwd * -1.0f, position + fwd * far_dist),   // far
    }};
    return Frustum(planes);
}

bool Frustum::intersects_aabb(const Vec3& min_corner,
                              const Vec3& max_corner) const noexcept {
    for (const FrustumPlane& plane : planes_) {
        // p-vertex: the corner farthest along the plane normal. If even it
        // is outside this plane, the whole box is outside.
        const Vec3 p_vertex{plane.normal.x >= 0.0f ? max_corner.x : min_corner.x,
                            plane.normal.y >= 0.0f ? max_corner.y : min_corner.y,
                            plane.normal.z >= 0.0f ? max_corner.z : min_corner.z};
        if (plane.distance_to_point(p_vertex) < 0.0f) {
            return false;
        }
    }
    return true;
}

}  // namespace cubestead::engine
