#pragma once

// Voxel raycast by grid traversal (Amanatides & Woo DDA): step cell by cell
// through the voxel grid until a solid cell is entered. This is O(cells
// crossed) and exact — no mesh collision tests (PRD rule).
//
// The raycaster knows nothing about blocks or chunks: the caller supplies
// an `is_solid(block_x, block_y, block_z)` predicate (the game passes
// "is this world cell a solid block?"), which keeps engine independent of
// game while letting the traversal live here.

#include <functional>

#include "vec3.hpp"

namespace cubestead::engine {

struct RaycastHit {
    bool hit = false;
    int block_x = 0;  // solid cell that was entered
    int block_y = 0;
    int block_z = 0;
    int normal_x = 0;  // face normal of the entered face (unit axis, or 0,0,0
    int normal_y = 0;  // when the ray starts inside a solid cell)
    int normal_z = 0;
    int place_x = 0;  // cell adjacent to the face (block + normal): where a
    int place_y = 0;  // placed block would go
    int place_z = 0;
    float distance = 0.0f;  // entry distance along the (normalized) ray;
                            // on a miss this is max_distance
};

// Casts a ray from `origin` along `direction` (normalized internally; the
// zero vector always misses) up to `max_distance` world units. Ties
// between axes at a cell corner resolve in X, then Y, then Z order.
[[nodiscard]] RaycastHit raycast_voxel(
    Vec3 origin, Vec3 direction, float max_distance,
    const std::function<bool(int, int, int)>& is_solid);

}  // namespace cubestead::engine
