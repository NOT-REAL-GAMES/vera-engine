#pragma once
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>

namespace engine::core {

// Vera renders manual cameras with a fixed vertical field of view and near plane.
// Anything drawn over the image (gizmos, markers) must project with the same values.
inline constexpr double kVerticalFovDegrees = 68.0;
inline constexpr double kNearPlane = 0.06;

// Free-fly camera with a 64-bit world position (for floating-origin rendering).
// Yaw 0 looks along -Z; pitch is clamped short of straight up/down.
struct FlyCamera {
    glm::dvec3 position{0.0, 0.0, 0.0};
    double yaw = 0.0;
    double pitch = 0.0;
    double lookSensitivity = 0.0028; // radians per pixel of mouse motion
    double speed = 4.0;              // world units per second
    double fastMultiplier = 4.0;     // while the fast key is held

    static constexpr double kMinSpeed = 0.05;
    static constexpr double kMaxSpeed = 2000.0;
    static constexpr double kSpeedStep = 1.25; // per scroll wheel notch

    struct MoveInput {
        bool forward = false, back = false, left = false, right = false, up = false, down = false, fast = false;
    };

    glm::dvec3 forward() const noexcept {
        return {std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch)};
    }
    // Up vector Vera pairs with this view direction.
    glm::dvec3 up() const noexcept {
        return std::abs(forward().y) > 0.999 ? glm::dvec3(0.0, 0.0, 1.0) : glm::dvec3(0.0, 1.0, 0.0);
    }
    glm::dvec3 target(double distance = 50.0) const noexcept { return position + forward() * distance; }

    // Place the camera at eye, facing target.
    void lookAt(const glm::dvec3 &eye, const glm::dvec3 &at) noexcept {
        position = eye;
        const glm::dvec3 d = at - eye;
        const double len = glm::length(d);
        if (len < 1e-9)
            return;
        yaw = std::atan2(d.x, -d.z);
        pitch = std::clamp(std::asin(d.y / len), -1.48, 1.48);
    }

    // Scale the speed exponentially: each notch multiplies it by kSpeedStep, so the
    // same wheel covers walking around a model and crossing a landscape.
    void adjustSpeed(double notches) noexcept {
        speed = std::clamp(speed * std::pow(kSpeedStep, notches), kMinSpeed, kMaxSpeed);
    }

    void look(double dxPixels, double dyPixels) noexcept {
        yaw += dxPixels * lookSensitivity;
        pitch = std::clamp(pitch - dyPixels * lookSensitivity, -1.48, 1.48);
    }

    void move(const MoveInput &in, double dt) noexcept {
        const glm::dvec3 fwd = forward();
        const glm::dvec3 right = glm::normalize(glm::cross(fwd, glm::dvec3(0.0, 1.0, 0.0)));
        const double step = speed * (in.fast ? fastMultiplier : 1.0) * dt;
        if (in.forward) position += fwd * step;
        if (in.back) position -= fwd * step;
        if (in.right) position += right * step;
        if (in.left) position -= right * step;
        if (in.up) position.y += step;
        if (in.down) position.y -= step;
    }
};

} // namespace engine::core
