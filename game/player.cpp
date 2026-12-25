#include "player.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "block.hpp"
#include "world.hpp"

namespace cubestead::game {
namespace {

using engine::Vec3;

constexpr float kEps = 0.001f;  // clearance kept after clamping to a face

struct BlockPos {
    int x = 0;
    int y = 0;
    int z = 0;
};

// All blocks matching `matches` whose unit cubes strictly overlap the
// given AABB. Touching faces (standing exactly on a floor) do not count
// as overlap.
template <typename Matches>
[[nodiscard]] std::vector<BlockPos> overlapping_blocks(const World& world,
                                                       const Vec3& min_corner,
                                                       const Vec3& max_corner,
                                                       Matches matches) {
    std::vector<BlockPos> hits;
    const int x0 = static_cast<int>(std::floor(min_corner.x));
    const int x1 = static_cast<int>(std::floor(max_corner.x));
    const int y0 = static_cast<int>(std::floor(min_corner.y));
    const int y1 = static_cast<int>(std::floor(max_corner.y));
    const int z0 = static_cast<int>(std::floor(min_corner.z));
    const int z1 = static_cast<int>(std::floor(max_corner.z));

    for (int by = y0; by <= y1; ++by) {
        for (int bz = z0; bz <= z1; ++bz) {
            for (int bx = x0; bx <= x1; ++bx) {
                const bool overlaps =
                    min_corner.x < static_cast<float>(bx + 1) &&
                    max_corner.x > static_cast<float>(bx) &&
                    min_corner.y < static_cast<float>(by + 1) &&
                    max_corner.y > static_cast<float>(by) &&
                    min_corner.z < static_cast<float>(bz + 1) &&
                    max_corner.z > static_cast<float>(bz);
                if (overlaps && matches(world.block_at_world(bx, by, bz))) {
                    hits.push_back(BlockPos{bx, by, bz});
                }
            }
        }
    }
    return hits;
}

[[nodiscard]] std::vector<BlockPos> overlapping_solids(const World& world,
                                                       const Vec3& min_corner,
                                                       const Vec3& max_corner) {
    return overlapping_blocks(world, min_corner, max_corner,
                              [](BlockType block) { return is_solid(block); });
}

[[nodiscard]] bool overlaps_water(const World& world, const Vec3& min_corner,
                                  const Vec3& max_corner) {
    return !overlapping_blocks(
                world, min_corner, max_corner,
                [](BlockType block) { return block == BlockType::Water; })
                .empty();
}

}  // namespace

Player::Player(Vec3 feet_position, float yaw_degrees, float pitch_degrees)
    : position_(feet_position),
      look_(Vec3{feet_position.x, feet_position.y + kEyeHeight, feet_position.z},
            yaw_degrees, pitch_degrees) {
    snap_render_state();  // bracket starts collapsed at the spawn pose
}

void Player::snap_render_state() noexcept {
    prev_position_ = position_;
    prev_yaw_degrees_ = look_.yaw_degrees();
    prev_pitch_degrees_ = look_.pitch_degrees();
}

Player::RenderPose Player::render_pose(float alpha) const noexcept {
    const float a = std::clamp(alpha, 0.0f, 1.0f);
    const Vec3 feet = prev_position_ + (position_ - prev_position_) * a +
                      Vec3{0.0f, dip_, 0.0f};  // landing dip (visual)

    // Shortest-arc yaw blend (both yaws are wrapped to [-180, 180), so
    // the difference lies in (-360, 360) and +540 keeps fmod positive).
    const float yaw_delta =
        std::fmod(look_.yaw_degrees() - prev_yaw_degrees_ + 540.0f, 360.0f) -
        180.0f;
    const float yaw = prev_yaw_degrees_ + yaw_delta * a;
    const float pitch = prev_pitch_degrees_ +
                        (look_.pitch_degrees() - prev_pitch_degrees_) * a;

    const engine::FreeCamera camera(
        Vec3{feet.x, feet.y + kEyeHeight, feet.z}, yaw, pitch);
    return RenderPose{camera.position(), camera.forward(), camera.right(),
                      camera.up()};
}

void Player::set_flying(bool flying) noexcept {
    if (flying == flying_) {
        return;
    }
    flying_ = flying;
    velocity_ = Vec3{};  // hover on enable; no leftover momentum on disable
    on_ground_ = false;
}

void Player::set_position(Vec3 feet_position) noexcept {
    position_ = feet_position;
    velocity_ = Vec3{};
    on_ground_ = false;
    in_water_ = false;
    look_.set_position(eye_position());
    snap_render_state();  // a teleport opens no interpolation bracket
}

void Player::damage(float amount) noexcept {
    if (amount > 0.0f) {
        health_ = std::max(0.0f, health_ - amount);
    }
}

void Player::respawn_at(Vec3 feet_position) noexcept {
    set_position(feet_position);
    health_ = kMaxHealth;
    air_seconds_ = kMaxAirSeconds;
    drown_accum_ = 0.0f;
    eye_submerged_ = false;
    death_cause_ = DeathCause::None;
    dip_ = 0.0f;
    dip_velocity_ = 0.0f;
    landing_impact_ = 0.0f;
    fov_kick_ = 0.0f;
}

float Player::render_fov_degrees() const noexcept {
    return std::clamp(look_.fov_degrees() + fov_kick_, 1.0f, 175.0f);
}

float Player::consume_landing_impact() noexcept {
    const float impact = landing_impact_;
    landing_impact_ = 0.0f;
    return impact;
}

void Player::register_landing(float impact_speed) noexcept {
    landing_impact_ = std::max(landing_impact_, impact_speed);
    dip_velocity_ -= impact_speed * 0.22f;  // camera-dip impulse
    if (impact_speed > kSafeLandingSpeed) {
        health_ = std::max(0.0f, health_ -
                                     (impact_speed - kSafeLandingSpeed) *
                                         kFallDamageScale);
        if (health_ <= 0.0f) {
            death_cause_ = DeathCause::Fall;
        }
    }
}

void Player::update_breathing(float dt, const World& world) {
    const int bx = static_cast<int>(std::floor(position_.x));
    const int by = static_cast<int>(std::floor(position_.y + kEyeHeight));
    const int bz = static_cast<int>(std::floor(position_.z));
    eye_submerged_ = world.block_at_world(bx, by, bz) == BlockType::Water;
    if (eye_submerged_) {
        air_seconds_ = std::max(0.0f, air_seconds_ - dt);
        if (air_seconds_ <= 0.0f) {
            drown_accum_ += dt;
            while (drown_accum_ >= 0.5f) {  // 1 hp per half second held
                drown_accum_ -= 0.5f;
                health_ = std::max(0.0f, health_ - 1.0f);
                if (health_ <= 0.0f) {
                    death_cause_ = DeathCause::Drowning;
                }
            }
        }
    } else {
        air_seconds_ =
            std::min(kMaxAirSeconds, air_seconds_ + dt * kAirRefillRate);
        drown_accum_ = 0.0f;
    }
}

void Player::step(float dt, const PlayerInput& input, const World& world) {
    if (!(dt > 0.0f) || !std::isfinite(dt)) {
        return;
    }

    // Bracket for render interpolation: remember where this step starts.
    prev_position_ = position_;
    prev_yaw_degrees_ = look_.yaw_degrees();
    prev_pitch_degrees_ = look_.pitch_degrees();

    // Water check at the pre-move position (flight overrides swimming).
    in_water_ = !flying_ && overlaps_water(world, bounds_min(), bounds_max());
    update_breathing(dt, world);

    // --- Horizontal wish direction (yaw-relative, pitch ignored) ---------
    const Vec3 fwd = look_.forward();
    const Vec3 forward_h = engine::normalized(Vec3{fwd.x, 0.0f, fwd.z});
    const Vec3 right_h = look_.right();

    Vec3 wish{};
    if (input.forward) {
        wish += forward_h;
    }
    if (input.back) {
        wish -= forward_h;
    }
    if (input.right) {
        wish += right_h;
    }
    if (input.left) {
        wish -= right_h;
    }
    if (engine::length_squared(wish) > 0.0f) {
        wish = engine::normalized(wish);  // diagonals are not faster
    }

    float speed =
        flying_
            ? (input.sprint ? kFlySpeed * kFlySprintMultiplier : kFlySpeed)
            : (input.sprint ? kWalkSpeed * kSprintMultiplier : kWalkSpeed);
    if (in_water_) {
        speed *= kSwimSpeedFactor;  // water drag (sprint still applies)
    }
    velocity_.x = wish.x * speed;
    velocity_.z = wish.z * speed;

    // --- Vertical ---------------------------------------------------------
    if (flying_) {
        // Creative flight: direct vertical velocity, no gravity or jump.
        // The axis-separated collision below still applies, so flight
        // respects floors, walls, and ceilings exactly like walking.
        velocity_.y = (input.up ? speed : 0.0f) - (input.down ? speed : 0.0f);
    } else if (in_water_) {
        // Swimming: sink slowly toward -kSwimSinkSpeed; holding jump
        // accelerates upward to kSwimUpSpeed. Because the check is any
        // overlap, ascent continues until the feet leave the water,
        // which is enough to climb onto a 1-block shore.
        if (input.jump) {
            velocity_.y =
                std::min(kSwimUpSpeed, velocity_.y + kSwimUpAccel * dt);
        } else {
            velocity_.y =
                std::max(-kSwimSinkSpeed, velocity_.y - kSwimGravity * dt);
        }
    } else {
        if (on_ground_ && input.jump) {
            velocity_.y = kJumpVelocity;
            on_ground_ = false;
        }
        velocity_.y -= kGravity * dt;
        if (velocity_.y < -kTerminalVelocity) {
            velocity_.y = -kTerminalVelocity;
        }
    }
    on_ground_ = false;  // re-earned below if the Y move lands on solid ground

    // --- Move + resolve, one axis at a time -------------------------------
    // X axis
    position_.x += velocity_.x * dt;
    if (velocity_.x != 0.0f) {
        const std::vector<BlockPos> solids =
            overlapping_solids(world, bounds_min(), bounds_max());
        if (!solids.empty()) {
            if (velocity_.x > 0.0f) {
                float limit = static_cast<float>(solids.front().x);
                for (const BlockPos& block : solids) {
                    limit = static_cast<float>(block.x) < limit
                                ? static_cast<float>(block.x)
                                : limit;
                }
                position_.x = limit - kHalfWidth - kEps;
            } else {
                float limit = static_cast<float>(solids.front().x + 1);
                for (const BlockPos& block : solids) {
                    limit = static_cast<float>(block.x + 1) > limit
                                ? static_cast<float>(block.x + 1)
                                : limit;
                }
                position_.x = limit + kHalfWidth + kEps;
            }
            velocity_.x = 0.0f;
        }
    }

    // Z axis
    position_.z += velocity_.z * dt;
    if (velocity_.z != 0.0f) {
        const std::vector<BlockPos> solids =
            overlapping_solids(world, bounds_min(), bounds_max());
        if (!solids.empty()) {
            if (velocity_.z > 0.0f) {
                float limit = static_cast<float>(solids.front().z);
                for (const BlockPos& block : solids) {
                    limit = static_cast<float>(block.z) < limit
                                ? static_cast<float>(block.z)
                                : limit;
                }
                position_.z = limit - kHalfWidth - kEps;
            } else {
                float limit = static_cast<float>(solids.front().z + 1);
                for (const BlockPos& block : solids) {
                    limit = static_cast<float>(block.z + 1) > limit
                                ? static_cast<float>(block.z + 1)
                                : limit;
                }
                position_.z = limit + kHalfWidth + kEps;
            }
            velocity_.z = 0.0f;
        }
    }

    // Y axis
    const float vy_before = velocity_.y;  // for landing registration
    position_.y += velocity_.y * dt;
    {
        const std::vector<BlockPos> solids =
            overlapping_solids(world, bounds_min(), bounds_max());
        if (!solids.empty()) {
            if (velocity_.y < 0.0f) {
                float top = static_cast<float>(solids.front().y + 1);
                for (const BlockPos& block : solids) {
                    top = static_cast<float>(block.y + 1) > top
                              ? static_cast<float>(block.y + 1)
                              : top;
                }
                position_.y = top;
                velocity_.y = 0.0f;
                on_ground_ = true;
                // Standing contact has vy ~ -0.5; a real landing is far
                // faster. Flight ignores landings entirely.
                if (!flying_ && vy_before < -5.0f) {
                    register_landing(-vy_before);
                }
            } else if (velocity_.y > 0.0f) {
                float bottom = static_cast<float>(solids.front().y);
                for (const BlockPos& block : solids) {
                    bottom = static_cast<float>(block.y) < bottom
                                 ? static_cast<float>(block.y)
                                 : bottom;
                }
                position_.y = bottom - kHeight - kEps;
                velocity_.y = 0.0f;
            }
        }
    }

    // Sprint FOV kick: ease toward the bonus while sprint input actually
    // moves the player, back to zero otherwise.
    const float h_speed = std::sqrt(velocity_.x * velocity_.x +
                                    velocity_.z * velocity_.z);
    const float kick_target =
        (input.sprint && h_speed > 1.0f) ? kSprintFovKickDegrees : 0.0f;
    fov_kick_ += (kick_target - fov_kick_) * std::min(1.0f, 8.0f * dt);

    // Landing-dip spring (visual only; render_pose applies the offset).
    dip_velocity_ +=
        (-kDipStiffness * dip_ - kDipDamping * dip_velocity_) * dt;
    dip_ += dip_velocity_ * dt;
    dip_ = std::clamp(dip_, -0.4f, 0.05f);

    look_.set_position(eye_position());
}

}  // namespace cubestead::game
