#include "voxel_raycast.hpp"

#include <cmath>
#include <limits>

namespace cubestead::engine {
namespace {

[[nodiscard]] int floor_to_int(float value) noexcept {
    return static_cast<int>(std::floor(value));
}

}  // namespace

RaycastHit raycast_voxel(Vec3 origin, Vec3 direction, float max_distance,
                         const std::function<bool(int, int, int)>& is_solid) {
    RaycastHit miss;
    miss.distance = max_distance > 0.0f ? max_distance : 0.0f;

    if (!(max_distance > 0.0f) || !std::isfinite(max_distance)) {
        return miss;
    }
    const float length = cubestead::engine::length(direction);
    if (!(length > 0.0f) || !std::isfinite(length)) {
        return miss;
    }
    const Vec3 dir = direction * (1.0f / length);

    int cell[3] = {floor_to_int(origin.x), floor_to_int(origin.y),
                   floor_to_int(origin.z)};

    // Starting inside a solid cell: report it with a zero normal (callers
    // treat the place cell as the block cell itself, which their placement
    // checks then reject because it is occupied).
    if (is_solid(cell[0], cell[1], cell[2])) {
        RaycastHit hit;
        hit.hit = true;
        hit.block_x = cell[0];
        hit.block_y = cell[1];
        hit.block_z = cell[2];
        hit.place_x = cell[0];
        hit.place_y = cell[1];
        hit.place_z = cell[2];
        hit.distance = 0.0f;
        return hit;
    }

    const float origin_components[3] = {origin.x, origin.y, origin.z};
    const float dir_components[3] = {dir.x, dir.y, dir.z};
    int step[3];
    float t_max[3];
    float t_delta[3];
    for (int axis = 0; axis < 3; ++axis) {
        const float d = dir_components[axis];
        if (d > 0.0f) {
            step[axis] = 1;
            const float boundary = static_cast<float>(cell[axis] + 1);
            t_max[axis] = (boundary - origin_components[axis]) / d;
            t_delta[axis] = 1.0f / d;
        } else if (d < 0.0f) {
            step[axis] = -1;
            const float boundary = static_cast<float>(cell[axis]);
            t_max[axis] = (boundary - origin_components[axis]) / d;
            t_delta[axis] = -1.0f / d;
        } else {
            step[axis] = 0;
            t_max[axis] = std::numeric_limits<float>::infinity();
            t_delta[axis] = std::numeric_limits<float>::infinity();
        }
    }

    for (;;) {
        // Advance along the axis whose next boundary is closest (ties: X,Y,Z).
        int axis = 0;
        if (t_max[1] < t_max[axis]) {
            axis = 1;
        }
        if (t_max[2] < t_max[axis]) {
            axis = 2;
        }

        const float t = t_max[axis];
        if (t > max_distance) {
            return miss;
        }

        cell[axis] += step[axis];
        t_max[axis] += t_delta[axis];

        if (is_solid(cell[0], cell[1], cell[2])) {
            RaycastHit hit;
            hit.hit = true;
            hit.block_x = cell[0];
            hit.block_y = cell[1];
            hit.block_z = cell[2];
            hit.normal_x = axis == 0 ? -step[0] : 0;
            hit.normal_y = axis == 1 ? -step[1] : 0;
            hit.normal_z = axis == 2 ? -step[2] : 0;
            hit.place_x = hit.block_x + hit.normal_x;
            hit.place_y = hit.block_y + hit.normal_y;
            hit.place_z = hit.block_z + hit.normal_z;
            hit.distance = t;
            return hit;
        }
    }
}

}  // namespace cubestead::engine
