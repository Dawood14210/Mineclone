#pragma once

// The player character: a 0.6 x 1.8 x 0.6 box (PRD) with gravity, jumping,
// and axis-separated AABB collision against the voxel world.
//
// Movement is integrated in fixed steps (kFixedStep = 1/60 s, matching the
// PRD's fixed 60 Hz simulation step): the caller accumulates frame time and
// calls step() a fixed number of times, so physics is deterministic and
// independent of render framerate. Collision moves one axis at a time
// (X, then Z, then Y) and clamps against the first solid blocks it
// overlaps, which gives natural wall sliding and stable standing. At the
// fixed step the fastest motion (terminal fall 50 blocks/s, sprint
// 9 blocks/s) moves less than one block per step, so a 1-block-thick floor
// or wall can never be tunnelled through.
//
// Position is the centre of the feet. Collision queries go through
// World::block_at_world in world coordinates, so chunk borders are handled
// exactly like anywhere else.
//
// Render interpolation (P2): step() records the pre-step state, and
// render_pose(alpha) blends between it and the current state so the
// camera moves smoothly at any refresh rate instead of jumping at
// 60 Hz physics ticks. Mouse rotation is applied before stepping, so
// the look direction tracks input with no extra lag; only translation
// (and, across a wrap, yaw via the shortest arc) is blended.
//
// Swimming (P2): when the box overlaps any water, gravity softens to a
// slow sink, horizontal speed drops, and holding jump swims upward
// (strong enough to climb out onto a 1-block shore). Creative flight
// (set_flying) overrides water physics. in_water() reports the state
// computed at the last step().
//
// Breathing (P2 extra): when the eye (not just the feet) is submerged,
// air drains over kMaxAirSeconds; empty lungs then take drowning damage
// (kDrownDamagePerSecond) until health runs out (dead()). Surfacing
// refills air three times faster than it drains. Applies in flight too
// — flying underwater still holds your breath. respawn_at() restores
// health/air at a new position; the caller picks a sensible spot.
//
// Game-feel extras (P2): sprinting eases the render FOV out by
// kSprintFovKickDegrees (render_fov_degrees), and hard landings kick a
// decaying camera-dip spring (applied inside render_pose), register a
// consumable impact for dust/sound effects, and hurt past
// kSafeLandingSpeed. Deaths record a DeathCause for messaging.

#include "free_camera.hpp"
#include "vec3.hpp"

namespace cubestead::game {

class World;

struct PlayerInput {
    bool forward = false;
    bool back = false;
    bool left = false;
    bool right = false;
    bool jump = false;
    bool sprint = false;
    bool up = false;    // fly-mode ascent (ignored while walking)
    bool down = false;  // fly-mode descent (ignored while walking)
};

class Player {
public:
    static constexpr float kHalfWidth = 0.3f;   // box is 0.6 wide
    static constexpr float kHeight = 1.8f;
    static constexpr float kEyeHeight = 1.62f;  // above the feet
    static constexpr float kWalkSpeed = 5.0f;   // blocks per second
    static constexpr float kSprintMultiplier = 1.8f;
    static constexpr float kFlySpeed = 10.0f;          // creative flight
    static constexpr float kFlySprintMultiplier = 2.0f;
    static constexpr float kSwimSpeedFactor = 0.55f;   // horizontal drag
    static constexpr float kSwimUpSpeed = 4.0f;        // jump-key ascent
    static constexpr float kSwimSinkSpeed = 2.5f;      // max sinking speed
    static constexpr float kSwimGravity = 12.0f;       // sinking accel
    static constexpr float kSwimUpAccel = 40.0f;       // ascent accel
    static constexpr float kMaxAirSeconds = 15.0f;     // full breath
    static constexpr float kAirRefillRate = 3.0f;      // x drain rate
    static constexpr float kMaxHealth = 20.0f;
    static constexpr float kDrownDamagePerSecond = 2.0f;
    static constexpr float kSprintFovKickDegrees = 8.0f;
    static constexpr float kSafeLandingSpeed = 14.0f;  // ~3-block fall
    static constexpr float kFallDamageScale = 0.5f;    // hp per speed over
    static constexpr float kDipStiffness = 140.0f;
    static constexpr float kDipDamping = 16.0f;
    static constexpr float kGravity = 30.0f;    // blocks per second squared
    static constexpr float kJumpVelocity = 10.0f;  // ~1.67 block jump height
    static constexpr float kTerminalVelocity = 50.0f;
    static constexpr float kFixedStep = 1.0f / 60.0f;

    Player(engine::Vec3 feet_position, float yaw_degrees = 0.0f,
           float pitch_degrees = 0.0f);

    [[nodiscard]] engine::Vec3 position() const noexcept { return position_; }
    [[nodiscard]] engine::Vec3 velocity() const noexcept { return velocity_; }
    [[nodiscard]] bool on_ground() const noexcept { return on_ground_; }

    [[nodiscard]] float yaw_degrees() const noexcept { return look_.yaw_degrees(); }
    [[nodiscard]] float pitch_degrees() const noexcept { return look_.pitch_degrees(); }
    [[nodiscard]] float fov_degrees() const noexcept { return look_.fov_degrees(); }

    // Sets the look field of view (settings menu).
    void set_fov_degrees(float fov_degrees) noexcept {
        look_.set_fov_degrees(fov_degrees);
    }

    // Creative flight (P2): while on, gravity/jump are replaced by direct
    // vertical velocity from PlayerInput::up/down (sprint boosts all axes).
    // Collision still applies on every axis. Toggling zeroes velocity, so
    // enabling flight hovers in place and disabling it starts a plain fall.
    [[nodiscard]] bool flying() const noexcept { return flying_; }
    void set_flying(bool flying) noexcept;

    // True when the player box overlapped water at the last step()
    // (always false while flying). Drives the HUD swim state.
    [[nodiscard]] bool in_water() const noexcept { return in_water_; }

    // Breathing/health (eye-submerged state from the last step()).
    [[nodiscard]] bool eye_submerged() const noexcept { return eye_submerged_; }
    [[nodiscard]] float air_fraction() const noexcept {
        return air_seconds_ / kMaxAirSeconds;
    }
    [[nodiscard]] float air_seconds() const noexcept { return air_seconds_; }
    [[nodiscard]] float health() const noexcept { return health_; }
    [[nodiscard]] bool dead() const noexcept { return health_ <= 0.0f; }

    enum class DeathCause { None, Drowning, Fall, Mob };
    [[nodiscard]] DeathCause death_cause() const noexcept { return death_cause_; }

    // Settings FOV plus the eased sprint kick (what the camera should use).
    [[nodiscard]] float render_fov_degrees() const noexcept;
    // Returns the hardest landing impact since the last call (blocks/s,
    // 0 when none) and clears it — for dust bursts/sounds in the app.
    float consume_landing_impact() noexcept;
    void damage(float amount) noexcept;
    // Damage from a creature's attack; a lethal hit records the cause
    // for the respawn message.
    void damage_from_mob(float amount) noexcept {
        damage(amount);
        if (dead()) {
            death_cause_ = DeathCause::Mob;
        }
    }
    // Teleports with full health/air (post-drowning respawn).
    void respawn_at(engine::Vec3 feet_position) noexcept;

    void add_rotation(float delta_yaw_degrees, float delta_pitch_degrees) noexcept {
        look_.add_rotation(delta_yaw_degrees, delta_pitch_degrees);
    }

    // Look directions (unit vectors, from the internal FreeCamera).
    [[nodiscard]] engine::Vec3 forward() const noexcept { return look_.forward(); }
    [[nodiscard]] engine::Vec3 right() const noexcept { return look_.right(); }
    [[nodiscard]] engine::Vec3 up() const noexcept { return look_.up(); }
    [[nodiscard]] engine::Vec3 eye_position() const noexcept {
        return engine::Vec3{position_.x, position_.y + kEyeHeight, position_.z};
    }

    // Interpolated camera pose for rendering (P2): eye blended between
    // the previous and current physics states by `alpha` (0 = state
    // before the last step, 1 = current; clamped to [0, 1]), look
    // vectors derived from the blended yaw/pitch.
    struct RenderPose {
        engine::Vec3 eye{};
        engine::Vec3 forward{};
        engine::Vec3 right{};
        engine::Vec3 up{};
    };
    [[nodiscard]] RenderPose render_pose(float alpha) const noexcept;

    // Collapses the interpolation bracket (previous := current) so the
    // next render_pose cannot swoop across a teleport, respawn, or a
    // pause/title gap where no physics ran.
    void snap_render_state() noexcept;

    // World-space AABB of the player box.
    [[nodiscard]] engine::Vec3 bounds_min() const noexcept {
        return engine::Vec3{position_.x - kHalfWidth, position_.y,
                            position_.z - kHalfWidth};
    }
    [[nodiscard]] engine::Vec3 bounds_max() const noexcept {
        return engine::Vec3{position_.x + kHalfWidth, position_.y + kHeight,
                            position_.z + kHalfWidth};
    }

    // Teleports the feet to a new position, zeroing velocity and grounding.
    void set_position(engine::Vec3 feet_position) noexcept;

    // Breath drain/refill + drowning damage for one step (eye check).
    void update_breathing(float dt, const World& world);

    // Landing registration: pending impact, dip impulse, fall damage.
    void register_landing(float impact_speed) noexcept;

    // Advances one fixed physics step (expected: dt == kFixedStep).
    void step(float dt, const PlayerInput& input, const World& world);

private:
    engine::Vec3 position_{};
    engine::Vec3 velocity_{};
    engine::FreeCamera look_;
    // Interpolation bracket: state as of the start of the last step().
    engine::Vec3 prev_position_{};
    float prev_yaw_degrees_ = 0.0f;
    float prev_pitch_degrees_ = 0.0f;
    bool on_ground_ = false;
    bool flying_ = false;
    bool in_water_ = false;
    bool eye_submerged_ = false;
    float air_seconds_ = kMaxAirSeconds;
    float health_ = kMaxHealth;
    float drown_accum_ = 0.0f;
    DeathCause death_cause_ = DeathCause::None;
    float fov_kick_ = 0.0f;       // eased sprint FOV bonus (degrees)
    float dip_ = 0.0f;            // camera-dip spring offset (<= ~0)
    float dip_velocity_ = 0.0f;
    float landing_impact_ = 0.0f;  // pending consume_landing_impact()
};

}  // namespace cubestead::game
