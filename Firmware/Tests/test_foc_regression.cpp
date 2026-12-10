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

TEST_CASE("FOC: ordinary closed-loop output, SVM and PI behavior remain deterministic") {
    CurrentLoop ordinary, observed;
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
        if (j == 0) {
            CHECK(ordinary.foc.final_v_alpha_ == doctest::Approx(-0.2));
            CHECK(ordinary.foc.final_v_beta_ == doctest::Approx(0.5));
        }
        if (j >= 150) {
            CHECK(std::hypot(ordinary.foc.final_v_alpha_, ordinary.foc.final_v_beta_) ==
                  doctest::Approx(0.8 * 12 / std::sqrt(3.0)));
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

TEST_CASE("FOC: audio correction keeps the raw measurement available for protection") {
    CurrentLoop loop;
    signal_injection::CurrentLoop audio;
    loop.foc.motor_audio_loop_ = &audio;
    loop.idq = {0.05f, 0.0f};
    loop.vdq = {0.006f, 0.0f};
    loop.foc.update(0);

    PhaseControlLaw<3>& foc = loop.foc;
    REQUIRE(foc.on_measurement(12.0f, std::array<float,3>{0.20f,-0.10f,-0.10f}, 0) ==
            Motor::ERROR_NONE);
    float pwm[3];
    std::optional<float> ibus;
    REQUIRE(foc.get_output(0, pwm, &ibus) == Motor::ERROR_NONE);
    CHECK(audio.feedback.valid);
    CHECK(audio.feedback.id == doctest::Approx(0.20));
    CHECK_FALSE(audio.feedback.saturated);
    CHECK(audio.feedback.vd == doctest::Approx(0.006 + 0.5 * 0.25 * (0.05 - 0.20)));
}

TEST_CASE("FOC: audio PWM retains fractional compare counts") {
    signal_injection::CurrentLoop audio;
    uint32_t total = 0;
    for (unsigned sample = 0; sample < 200; ++sample) {
        const auto ticks = audio.quantize(0, 1750.25f, 3500);
        CHECK((ticks == 1750 || ticks == 1751));
        total += ticks;
        CHECK(audio.quantize(1, 0.0f, 3500) == 0);
        CHECK(audio.quantize(2, 3500.0f, 3500) == 3500);
    }
    CHECK(total == 350050);
}

TEST_CASE("FOC: direct voltage passes the modulation limiter and can trip on raw current") {
    CurrentLoop loop;
    signal_injection::CurrentLoop audio;
    loop.foc.motor_audio_loop_ = &audio;
    loop.idq = {0.0f, 0.0f};
    audio.direct_current_limit = 0.12f;
    audio.direct_vector_peak_limit = 0.30f;
    SUBCASE("d-axis voltage") {
        audio.target = signal_injection::Target::vd_voltage;
        loop.vdq = {20.0f, 0.0f};
    }
    SUBCASE("q-axis voltage") {
        audio.target = signal_injection::Target::vq_voltage;
        loop.vdq = {0.0f, -20.0f};
    }

    PhaseControlLaw<3>& foc = loop.foc;
    loop.foc.update(0);
    REQUIRE(foc.on_measurement(12.0f, std::array<float,3>{0.04f,-0.02f,-0.02f}, 0) ==
            Motor::ERROR_NONE);
    float pwm[3];
    std::optional<float> ibus;
    REQUIRE(foc.get_output(0, pwm, &ibus) == Motor::ERROR_NONE);
    CHECK(audio.feedback.saturated);
    CHECK(std::hypot(audio.feedback.vd, audio.feedback.vq) ==
          doctest::Approx(0.8 * 12 / std::sqrt(3.0)));
    REQUIRE(foc.on_measurement(12.0f, std::array<float,3>{0.31f,-0.155f,-0.155f}, 0) ==
            Motor::ERROR_NONE);
    CHECK(foc.get_output(0, pwm, &ibus) == Motor::ERROR_CURRENT_LIMIT_VIOLATION);
}
