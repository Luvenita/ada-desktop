#pragma once
// Spring physics for UI animation (SwiftUI-style response / damping fraction parameters).
#include <cmath>

namespace ada {

struct SpringParams {
    float response = 0.35f;        // seconds, period of the undamped oscillation
    float dampingFraction = 0.82f; // 1 = critically damped, < 1 bouncy
};

namespace springs {
inline constexpr SpringParams snappy{0.28f, 0.90f};
inline constexpr SpringParams smooth{0.38f, 1.00f};
inline constexpr SpringParams bouncy{0.42f, 0.72f};   // island expand
inline constexpr SpringParams gentle{0.50f, 0.95f};
inline constexpr SpringParams quick{0.18f, 1.00f};    // hover highlights
} // namespace springs

class Spring {
public:
    Spring() = default;
    explicit Spring(float v, SpringParams p = {}) : value_(v), target_(v), p_(p) {}

    float value() const { return value_; }
    float target() const { return target_; }
    float velocity() const { return velocity_; }
    operator float() const { return value_; }

    void set_params(SpringParams p) { p_ = p; }
    void set(float target) { target_ = target; }
    void set(float target, SpringParams p) { target_ = target; p_ = p; }
    void snap(float v) { value_ = target_ = v; velocity_ = 0; }
    void kick(float velocity) { velocity_ += velocity; }

    bool moving() const {
        return std::fabs(value_ - target_) > epsilon_ || std::fabs(velocity_) > epsilon_ * 10.f;
    }
    void set_epsilon(float e) { epsilon_ = e; }

    // Advances the simulation; returns true while still in motion.
    bool step(float dt) {
        if (!moving()) {
            value_ = target_;
            velocity_ = 0;
            return false;
        }
        const float twoPi = 6.28318530718f;
        const float k = (twoPi / p_.response) * (twoPi / p_.response);
        const float c = 4.f * 3.14159265359f * p_.dampingFraction / p_.response;
        dt = std::fmin(dt, 0.064f);
        const float h = 1.f / 480.f;
        while (dt > 0) {
            float s = std::fmin(dt, h);
            float a = -k * (value_ - target_) - c * velocity_;
            velocity_ += a * s;
            value_ += velocity_ * s;
            dt -= s;
        }
        if (!moving()) {
            value_ = target_;
            velocity_ = 0;
            return false;
        }
        return true;
    }

private:
    float value_ = 0, target_ = 0, velocity_ = 0;
    float epsilon_ = 0.001f;
    SpringParams p_{};
};

inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
inline float smoothstep(float a, float b, float x) {
    float t = clamp01((x - a) / (b - a));
    return t * t * (3 - 2 * t);
}
inline float ease_out_cubic(float t) { t = clamp01(t); float u = 1 - t; return 1 - u * u * u; }

} // namespace ada
