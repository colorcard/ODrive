#include <doctest.h>
#include "MotorControl/foc.hpp"
#include <board.h>

extern "C" float our_arm_sin_f32(float phase) { return std::sin(phase); }
extern "C" float our_arm_cos_f32(float phase) { return std::cos(phase); }

namespace {
struct CurrentLoop {
    FieldOrientedController foc{};
    float2D idq{0.0f, 0.5f};
    float2D vdq{0.0f, 0.0f};
    float phase = 0.0f;
    float phase_velocity = 0.0f;

    CurrentLoop() {
        foc.Idq_setpoint_src_.connect_to(&idq);
        foc.Vdq_setpoint_src_.connect_to(&vdq);
        foc.phase_src_.connect_to(&phase);
        foc.phase_vel_src_.connect_to(&phase_velocity);
        foc.enable_current_control_src_ = true;
        foc.pi_gains_ = float2D{1.0f, 100.0f};
        foc.reset();
    }
};
}

TEST_CASE("FOC: telemetry has no effect on closed-loop output, SVM or PI state") {
    CurrentLoop ordinary, observed;
    motor_audio::Feedback feedback;
    observed.foc.motor_audio_feedback_ = &feedback;
    PhaseControlLaw<3>& normal = ordinary.foc;
    PhaseControlLaw<3>& traced = observed.foc;
    float initial_pwm[3];
    std::optional<float> initial_current;
    REQUIRE(normal.get_output(0, initial_pwm, &initial_current) ==
            Motor::ERROR_CONTROLLER_INITIALIZING);

    for (uint32_t j = 0; j < 200; ++j) {
        const uint32_t timestamp = j * 21000;
        ordinary.idq = observed.idq = {
            j < 100 ? 0.0f : 0.05f,
            j < 150 ? 0.5f : 20.0f,
        };
        ordinary.phase = observed.phase = 0.02f * static_cast<float>(j);
        ordinary.foc.update(timestamp);
        observed.foc.update(timestamp);
        const std::array<float, 3> phase_currents{0.2f, -0.1f, -0.1f};
        REQUIRE(normal.on_measurement(12.0f, phase_currents, timestamp) == Motor::ERROR_NONE);
        REQUIRE(traced.on_measurement(12.0f, phase_currents, timestamp) == Motor::ERROR_NONE);
        float a[3], b[3];
        std::optional<float> ia, ib;
        REQUIRE(normal.get_output(timestamp, a, &ia) == Motor::ERROR_NONE);
        REQUIRE(traced.get_output(timestamp, b, &ib) == Motor::ERROR_NONE);
        for (int k = 0; k < 3; ++k) {
            CHECK(a[k] == b[k]);
            CHECK(a[k] >= 0.0f);
            CHECK(a[k] <= 1.0f);
        }
        CHECK(ia == ib);
        CHECK(ordinary.foc.v_current_control_integral_d_ == observed.foc.v_current_control_integral_d_);
        CHECK(ordinary.foc.v_current_control_integral_q_ == observed.foc.v_current_control_integral_q_);
        CHECK(feedback.valid);
        CHECK(feedback.saturated == (j >= 150));
        if (j == 0) {
            CHECK(feedback.id == doctest::Approx(0.2));
            CHECK(feedback.iq == doctest::Approx(0.0));
            CHECK(feedback.vd == doctest::Approx(-0.2));
            CHECK(feedback.vq == doctest::Approx(0.5));
        }
        if (feedback.saturated) {
            CHECK(std::hypot(feedback.vd, feedback.vq) == doctest::Approx(0.8 * 12 / std::sqrt(3.0)));
        }
    }
}

TEST_CASE("FOC: voltage-only control and protection errors remain available") {
    CurrentLoop loop;
    PhaseControlLaw<3>& foc = loop.foc;
    loop.foc.enable_current_control_src_ = false;
    loop.vdq = {0.3f, 0.4f};
    loop.foc.update(0);
    REQUIRE(foc.on_measurement(12.0f, std::array<float,3>{0.0f,0.0f,0.0f}, 0) == Motor::ERROR_NONE);
    float pwm[3];
    std::optional<float> ibus;
    REQUIRE(foc.get_output(0, pwm, &ibus) == Motor::ERROR_NONE);
    CHECK(loop.foc.final_v_alpha_ == doctest::Approx(0.3));
    CHECK(loop.foc.final_v_beta_ == doctest::Approx(0.4));
    loop.foc.update(21000);
    CHECK(foc.get_output(21000, pwm, &ibus) == Motor::ERROR_BAD_TIMING);
}
