// M0 unit tests: free-camera maths and the FPS counter.
//
// These are pure-logic tests (no raylib, no window), so they run headlessly:
//   ctest --test-dir build

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include <cmath>
#include <string>

#include "fps_counter.hpp"
#include "free_camera.hpp"
#include "vec3.hpp"

using namespace cubestead::engine;

namespace {

bool is_near(float a, float b, float eps = 1e-4f) {
    return std::fabs(a - b) <= eps;
}

bool vec_near(const Vec3& a, const Vec3& b, float eps = 1e-4f) {
    return is_near(a.x, b.x, eps) && is_near(a.y, b.y, eps) && is_near(a.z, b.z, eps);
}

constexpr float kApprox = 1e-3f;

}  // namespace

TEST_CASE("Vec3 arithmetic") {
    const Vec3 a{1.0f, 2.0f, 3.0f};
    const Vec3 b{4.0f, -5.0f, 6.0f};
    CHECK(vec_near(a + b, Vec3{5.0f, -3.0f, 9.0f}));
    CHECK(vec_near(a - b, Vec3{-3.0f, 7.0f, -3.0f}));
    CHECK(vec_near(a * 2.0f, Vec3{2.0f, 4.0f, 6.0f}));
    CHECK(is_near(length(Vec3{3.0f, 4.0f, 0.0f}), 5.0f));
    CHECK(vec_near(cross(Vec3{1.0f, 0.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}),
                   Vec3{0.0f, 0.0f, 1.0f}));
    // Zero vector normalizes to zero, not NaN.
    CHECK(vec_near(normalized(Vec3{0.0f, 0.0f, 0.0f}), Vec3{0.0f, 0.0f, 0.0f}));
}

TEST_CASE("FreeCamera default orientation looks along -Z") {
    const FreeCamera camera;
    CHECK(vec_near(camera.forward(), Vec3{0.0f, 0.0f, -1.0f}, kApprox));
    CHECK(vec_near(camera.right(), Vec3{1.0f, 0.0f, 0.0f}, kApprox));
}

TEST_CASE("FreeCamera yaw rotates the view") {
    FreeCamera camera;
    camera.add_rotation(90.0f, 0.0f);  // turn right: -Z -> +X
    CHECK(vec_near(camera.forward(), Vec3{1.0f, 0.0f, 0.0f}, kApprox));
    camera.add_rotation(-90.0f, 0.0f);  // back to -Z
    CHECK(vec_near(camera.forward(), Vec3{0.0f, 0.0f, -1.0f}, kApprox));
}

TEST_CASE("FreeCamera yaw wraps into [-180, 180)") {
    FreeCamera camera;
    camera.add_rotation(350.0f, 0.0f);
    CHECK(is_near(camera.yaw_degrees(), -10.0f, kApprox));
    camera.add_rotation(20.0f, 0.0f);
    CHECK(is_near(camera.yaw_degrees(), 10.0f, kApprox));
    camera.add_rotation(-190.0f, 0.0f);
    // +10 - 190 = -180, which is inside [-180, 180).
    CHECK(is_near(camera.yaw_degrees(), -180.0f, kApprox));
}

TEST_CASE("FreeCamera pitch is clamped so the view never flips") {
    FreeCamera camera;
    camera.add_rotation(0.0f, 500.0f);
    CHECK(is_near(camera.pitch_degrees(), 89.0f, kApprox));
    camera.add_rotation(0.0f, -500.0f);
    CHECK(is_near(camera.pitch_degrees(), -89.0f, kApprox));
}

TEST_CASE("FreeCamera constructor clamps pitch and FOV") {
    const FreeCamera high(Vec3{}, 0.0f, 999.0f, 999.0f);
    CHECK(is_near(high.pitch_degrees(), 89.0f, kApprox));
    CHECK(is_near(high.fov_degrees(), 179.0f, kApprox));
    const FreeCamera low(Vec3{}, 270.0f, -999.0f, -5.0f);
    CHECK(is_near(low.yaw_degrees(), -90.0f, kApprox));
    CHECK(is_near(low.pitch_degrees(), -89.0f, kApprox));
    CHECK(is_near(low.fov_degrees(), 1.0f, kApprox));
}

TEST_CASE("FreeCamera moves forward along its view direction") {
    FreeCamera camera(Vec3{0.0f, 0.0f, 0.0f}, 0.0f, 0.0f);
    camera.set_move_speed(10.0f);
    FreeCameraInput input{};
    input.forward = true;
    camera.update(input, 0.5f);
    CHECK(vec_near(camera.position(), Vec3{0.0f, 0.0f, -5.0f}, kApprox));
}

TEST_CASE("FreeCamera diagonal movement is not faster than straight") {
    FreeCamera camera(Vec3{0.0f, 0.0f, 0.0f}, 0.0f, 0.0f);
    camera.set_move_speed(10.0f);
    FreeCameraInput input{};
    input.forward = true;
    input.right = true;
    camera.update(input, 1.0f);
    // Distance travelled must equal speed * time, not speed * sqrt(2) * time.
    CHECK(is_near(length(camera.position()), 10.0f, kApprox));
}

TEST_CASE("FreeCamera sprint multiplies speed; up/down are world-space") {
    FreeCamera camera(Vec3{0.0f, 0.0f, 0.0f}, 90.0f, 0.0f);  // looking +X
    camera.set_move_speed(10.0f);
    camera.set_sprint_multiplier(3.0f);

    FreeCameraInput input{};
    input.forward = true;
    input.sprint = true;
    camera.update(input, 1.0f);
    CHECK(vec_near(camera.position(), Vec3{30.0f, 0.0f, 0.0f}, kApprox));

    input = FreeCameraInput{};
    input.up = true;
    camera.update(input, 1.0f);
    CHECK(vec_near(camera.position(), Vec3{30.0f, 10.0f, 0.0f}, kApprox));

    input = FreeCameraInput{};
    input.down = true;
    camera.update(input, 1.0f);
    CHECK(vec_near(camera.position(), Vec3{30.0f, 0.0f, 0.0f}, kApprox));
}

TEST_CASE("FreeCamera ignores non-positive or non-finite delta time") {
    FreeCamera camera(Vec3{1.0f, 2.0f, 3.0f}, 0.0f, 0.0f);
    FreeCameraInput input{};
    input.forward = true;
    camera.update(input, 0.0f);
    camera.update(input, -1.0f);
    CHECK(vec_near(camera.position(), Vec3{1.0f, 2.0f, 3.0f}));
}

TEST_CASE("FpsCounter reports ~60 FPS for steady 60 Hz frames") {
    FpsCounter counter(1.0);  // smoothing 1 = latest frame only
    for (int i = 0; i < 120; ++i) {
        counter.add_frame(1.0 / 60.0);
    }
    CHECK(counter.frames() == 120);
    CHECK(counter.fps() == doctest::Approx(60.0).epsilon(0.01));
    CHECK(counter.frame_time_ms() == doctest::Approx(1000.0 / 60.0).epsilon(0.01));
    CHECK(counter.format().rfind("FPS:", 0) == 0);
}

TEST_CASE("FpsCounter EMA smooths jitter") {
    FpsCounter counter(0.1);
    counter.add_frame(1.0 / 60.0);
    const double first = counter.fps();
    counter.add_frame(1.0 / 10.0);  // one slow frame must not crater the average
    CHECK(counter.fps() < first);
    CHECK(counter.fps() > 10.0);
}

TEST_CASE("FpsCounter ignores invalid samples and resets cleanly") {
    FpsCounter counter;
    CHECK(counter.fps() == 0.0);
    counter.add_frame(0.0);
    counter.add_frame(-1.0);
    CHECK(counter.frames() == 0);
    counter.add_frame(1.0 / 60.0);
    CHECK(counter.frames() == 1);
    counter.reset();
    CHECK(counter.frames() == 0);
    CHECK(counter.fps() == 0.0);
}
