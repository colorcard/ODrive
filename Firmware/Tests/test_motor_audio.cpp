#include <doctest.h>
#include <functional>
#include <limits>
#include <optional>

#include "autogen/interfaces.hpp"
#include "MotorControl/component.hpp"
#include "MotorControl/motor_audio.hpp"

// Compile the production axis adapter against only the board services it uses.
// osDelay advances exactly eight mock control interrupts and never touches hardware.
#define __ODRIVE_MAIN_H
#define CRITICAL_SECTION() if (true)
constexpr int current_meas_hz = 8000;
constexpr float current_meas_period = 1.0f / current_meas_hz;
constexpr int GPIO_COUNT = 8;
static float vbus_voltage = 12.0f;
static float our_arm_sin_f32(float phase) { return std::sin(phase); }
static std::function<void()> control_iteration;
static void osDelay(int) { for (int j = 0; j < 8; ++j) control_iteration(); }

struct Encoder {
    using Interface = ODriveIntf::EncoderIntf;
    using Mode = Interface::Mode;
    using Error = Interface::Error;
    static constexpr auto MODE_INCREMENTAL = Interface::MODE_INCREMENTAL;
    static constexpr auto ERROR_NONE = Interface::ERROR_NONE;
    struct { Mode mode = MODE_INCREMENTAL; int32_t cpr = 16384; int32_t direction = 1;
             int32_t phase_offset = 0; float phase_offset_float = 0.0f; } config_;
    Mode mode_ = MODE_INCREMENTAL;
    Error error_ = ERROR_NONE;
    bool is_ready_ = true;
    int32_t shadow_count_ = 0;
    OutputPort<float> phase_{0.0f}, phase_vel_{0.0f}, vel_estimate_{0.0f};
};

struct Motor : ODriveIntf::MotorIntf {
    struct { MotorType motor_type = MOTOR_TYPE_HIGH_CURRENT; float phase_resistance = 0.11495f;
             float phase_inductance = 15.49e-6f; float current_control_bandwidth = 1300.0f;
             int32_t pole_pairs = 7; } config_;
    struct Foc {
        std::optional<float2D> pi_gains_ = float2D{1.0f, 1.0f};
        bool enable_current_control_src_ = false;
        InputPort<float2D> Idq_setpoint_src_, Vdq_setpoint_src_;
        InputPort<float> phase_src_, phase_vel_src_;
        signal_injection::CurrentLoop* motor_audio_loop_ = nullptr;
    } current_control_;
    OutputPort<float2D> Idq_setpoint_{{0.0f,0.0f}}, Vdq_setpoint_{{0.0f,0.0f}};
    Error error_ = ERROR_NONE;
    std::optional<Iph_ABC_t> current_meas_ = Iph_ABC_t{0.0f, 0.0f, 0.0f};
    bool is_calibrated_ = true;
    bool is_armed_ = false;
    int arm_count = 0;
    float effective_current_lim_ = 1.0f;
    void arm(Foc*) { is_armed_ = true; ++arm_count; }
    void disarm() { is_armed_ = false; }
};

struct Endstop {
    struct { bool enabled = false; } config_;
    bool get_state() const { return false; }
};

struct ODrive {
    using GpioMode = ODriveIntf::GpioMode;
    using Error = ODriveIntf::Error;
    static constexpr auto ERROR_NONE = ODriveIntf::ERROR_NONE;
    struct { float dc_bus_undervoltage_trip_level = 9.0f; float dc_bus_overvoltage_trip_level = 15.0f;
             GpioMode gpio_modes[GPIO_COUNT]{}; } config_;
    Error error_ = ERROR_NONE;
    struct {
        void begin_manual(int) {}
        void store_manual(int, const std::array<float, 6>&) {}
        uint32_t manual_rows(int) const { return 0; }
    } oscilloscope_;
};
static ODrive odrv;

class Axis : public ODriveIntf::AxisIntf {
public:
    struct { bool enable_sensorless_mode = false; } config_;
    struct { struct { uint16_t gpio_num = 0; } config_; } mechanical_brake_;
    Error error_ = ERROR_NONE;
    int axis_num_ = 0;
    AxisState current_state_ = AXIS_STATE_IDLE;
    AxisState requested_state_ = AXIS_STATE_UNDEFINED;
    Encoder encoder_;
    Motor motor_;
    Endstop min_endstop_, max_endstop_;
    MotorAudio audio{*this};
    void set_step_dir_active(bool) {}
    void watchdog_feed() {}
    bool check_for_errors() const { return error_ == ERROR_NONE; }
};

#include "MotorControl/motor_audio.cpp"

namespace {
struct Session {
    Axis axis;
    uint32_t ticks = 0;
    uint32_t armed_ticks = 0;
    using Scenario = std::function<void(Session&, signal_injection::Feedback&)>;

    void run(Scenario scenario = {}) {
        axis.current_state_ = Axis::AXIS_STATE_MOTOR_AUDIO;
        axis.requested_state_ = Axis::AXIS_STATE_UNDEFINED;
        control_iteration = [&] {
            REQUIRE(++ticks <= 30000);
            axis.encoder_.phase_ = 0.0f;
            axis.encoder_.phase_vel_ = 0.0f;
            axis.encoder_.vel_estimate_ = 0.0f;
            auto& foc = axis.motor_.current_control_;
            signal_injection::Feedback feedback;
            if (axis.motor_.is_armed_) {
                ++armed_ticks;
                REQUIRE(foc.motor_audio_loop_ != nullptr);
                const auto idq = foc.Idq_setpoint_src_.present().value();
                REQUIRE(idq.second == 0.0f);
                feedback.id = idq.first;
                feedback.valid = true;
            }
            if (scenario) scenario(*this, feedback);
            if (foc.motor_audio_loop_) foc.motor_audio_loop_->feedback = feedback;
            axis.audio.update();
        };
        axis.audio.run();
        control_iteration = {};
        axis.current_state_ = Axis::AXIS_STATE_IDLE;
    }
};
}

TEST_CASE("motor audio: waveform phase and fade") {
    signal_injection::Signal signal;
    signal.start({80.0f, 0.1f, 1.0f}, current_meas_period);
    float previous_phase = 0.0f;
    uint32_t wraps = 0;
    while (signal.tick(0.20f, false, our_arm_sin_f32)) {
        REQUIRE(signal.phase >= 0.0f);
        REQUIRE(signal.phase < signal_injection::two_pi);
        const float interval = signal.phase - previous_phase;
        if (interval < 0.0f) ++wraps;
        CHECK((interval < 0.0f ? interval + signal_injection::two_pi : interval) ==
              doctest::Approx(signal_injection::two_pi * 80.0f / current_meas_hz).epsilon(1e-5));
        CHECK(signal.reference == doctest::Approx(
            signal.amplitude * std::sin(static_cast<double>(signal.ticks) *
                                        6.283185307179586 * 80.0 / current_meas_hz)).epsilon(2e-3));
        previous_phase = signal.phase;
    }
    CHECK(wraps == 79);
    CHECK(signal.ticks == 8000);
    CHECK(signal.reference == 0.0f);
}

TEST_CASE("motor audio: requests are bounded and motion modes are mutually exclusive") {
    Session test;
    auto& axis = test.axis;
    auto& audio = axis.audio;
    CHECK(audio.get_maximum_frequency() == doctest::Approx(103.4507));
    CHECK_FALSE(audio.start(440.0f, 0.1f, 1.0f));
    CHECK_FALSE(audio.start(19.0f, 0.1f, 1.0f));
    CHECK_FALSE(audio.start(80.0f, -0.01f, 1.0f));
    CHECK_FALSE(audio.start(80.0f, 0.21f, 1.0f));
    CHECK_FALSE(audio.start(80.0f, 0.1f, 3.1f));
    CHECK_FALSE(audio.start(80.0f, 0.1f, 0.01f));
    CHECK_FALSE(audio.start(std::numeric_limits<float>::quiet_NaN(), 0.1f, 1.0f));
    axis.current_state_ = Axis::AXIS_STATE_CLOSED_LOOP_CONTROL;
    CHECK_FALSE(audio.start(80.0f, 0.05f, 0.1f));
    CHECK(audio.get_request_error() == MotorAudio::ERROR_BUSY);
    axis.current_state_ = Axis::AXIS_STATE_IDLE;
    axis.encoder_.is_ready_ = false;
    CHECK_FALSE(audio.start(80.0f, 0.05f, 0.1f));
    CHECK(audio.get_request_error() == MotorAudio::ERROR_ENCODER);
    axis.encoder_.is_ready_ = true;
    axis.motor_.current_meas_.reset();
    CHECK_FALSE(audio.start(80.0f, 0.05f, 0.1f));
    CHECK(audio.get_request_error() == MotorAudio::ERROR_CURRENT_FEEDBACK);
    axis.motor_.current_meas_ = Iph_ABC_t{0.0f, 0.0f, 0.0f};
    test.run();
    CHECK(audio.get_request_error() == MotorAudio::ERROR_NOT_REQUESTED);
    CHECK(axis.motor_.arm_count == 0);
    REQUIRE(audio.start(80.0f, 0.05f, 0.1f));
    audio.cancel_queued();
    CHECK(audio.get_stop_reason() == MotorAudio::STOP_REASON_STATE_CHANGED);
    CHECK(axis.motor_.arm_count == 0);
}

TEST_CASE("motor audio: qualification, automatic finish, manual fade and interrupted state") {
    SUBCASE("automatic completion and thermal derating") {
        Session test;
        test.axis.motor_.effective_current_lim_ = 0.25f;
        REQUIRE(test.axis.audio.start(80.0f, 0.20f, 0.1f));
        test.run([](Session& s, signal_injection::Feedback&) {
            if (s.ticks <= 800) CHECK_FALSE(s.axis.motor_.is_armed_);
            CHECK(std::abs(s.axis.audio.get_id_setpoint()) <= 0.0625f);
        });
        CHECK(test.axis.audio.current_limited_);
        CHECK(test.axis.audio.get_status() == MotorAudio::STATUS_COMPLETED);
        CHECK(test.axis.audio.get_stop_reason() == MotorAudio::STOP_REASON_DURATION);
        CHECK(test.axis.audio.get_elapsed_time() == doctest::Approx(0.1));
        CHECK(test.axis.motor_.arm_count == 1);
        CHECK_FALSE(test.axis.motor_.is_armed_);
        CHECK(test.axis.audio.get_id_setpoint() == 0.0f);
    }
    SUBCASE("stop while queued never arms") {
        Session test;
        REQUIRE(test.axis.audio.start(80.0f, 0.1f, 0.5f));
        REQUIRE(test.axis.audio.stop());
        test.run();
        CHECK(test.axis.audio.get_status() == MotorAudio::STATUS_STOPPED);
        CHECK(test.axis.motor_.arm_count == 0);
    }
    SUBCASE("stop while playing ramps down") {
        Session test;
        REQUIRE(test.axis.audio.start(80.0f, 0.1f, 0.5f));
        test.run([](Session& s, signal_injection::Feedback&) {
            if (s.armed_ticks == 200) REQUIRE(s.axis.audio.stop());
        });
        CHECK(test.armed_ticks >= 350);
        CHECK(test.armed_ticks <= 360);
        CHECK(test.axis.audio.get_stop_reason() == MotorAudio::STOP_REASON_REQUESTED);
        CHECK_FALSE(test.axis.motor_.is_armed_);
    }
    SUBCASE("request to switch mode disarms and clears queued motion") {
        Session test;
        REQUIRE(test.axis.audio.start(80.0f, 0.1f, 0.5f));
        test.run([](Session& s, signal_injection::Feedback&) {
            if (s.armed_ticks == 4) s.axis.requested_state_ = Axis::AXIS_STATE_CLOSED_LOOP_CONTROL;
        });
        CHECK(test.axis.audio.get_stop_reason() == MotorAudio::STOP_REASON_STATE_CHANGED);
        CHECK(test.axis.requested_state_ == Axis::AXIS_STATE_UNDEFINED);
        CHECK_FALSE(test.axis.motor_.is_armed_);
    }
}

TEST_CASE("motor audio: hardware and tracking faults immediately remove the reference") {
    Session test;
    unsigned trigger = 3;
    std::function<void(Session&, signal_injection::Feedback&)> inject;
    auto expected = MotorAudio::ERROR_NONE;
    SUBCASE("watchdog") {
        inject = [](Session& s, signal_injection::Feedback&) { s.axis.error_ = Axis::ERROR_WATCHDOG_TIMER_EXPIRED; };
        expected = MotorAudio::ERROR_WATCHDOG;
    }
    SUBCASE("motor temperature") {
        inject = [](Session& s, signal_injection::Feedback&) { s.axis.motor_.error_ = Motor::ERROR_FET_THERMISTOR_OVER_TEMP; };
        expected = MotorAudio::ERROR_AXIS_FAULT;
    }
    SUBCASE("encoder movement") {
        inject = [](Session& s, signal_injection::Feedback&) { s.axis.encoder_.shadow_count_ = 100; };
        expected = MotorAudio::ERROR_MOVEMENT;
    }
    SUBCASE("Iq outside safe envelope") {
        inject = [](Session&, signal_injection::Feedback& f) { f.iq = 0.18f; };
        expected = MotorAudio::ERROR_UNEXPECTED_IQ;
    }
    SUBCASE("over-current") {
        inject = [](Session&, signal_injection::Feedback& f) { f.id = 1.05f; };
        expected = MotorAudio::ERROR_OVER_CURRENT;
    }
    SUBCASE("persistent current tracking fault") {
        trigger = 300;
        inject = [](Session&, signal_injection::Feedback& f) { f.id += 0.3f; };
        expected = MotorAudio::ERROR_TRACKING;
    }
    SUBCASE("persistent PWM voltage saturation") {
        trigger = 300;
        inject = [](Session&, signal_injection::Feedback& f) { f.saturated = true; };
        expected = MotorAudio::ERROR_SATURATION;
    }
    SUBCASE("FOC feedback stops being updated") {
        inject = [](Session&, signal_injection::Feedback& f) { f.valid = false; };
        expected = MotorAudio::ERROR_CURRENT_FEEDBACK;
    }
    REQUIRE(test.axis.audio.start(80.0f, 0.1f, 0.5f));
    test.run([&](Session& s, signal_injection::Feedback& f) {
        if (s.armed_ticks >= trigger) inject(s, f);
    });
    CHECK(test.axis.audio.get_error() == expected);
    CHECK(test.axis.audio.get_stop_reason() == MotorAudio::STOP_REASON_FAULT);
    CHECK(test.axis.audio.get_id_setpoint() == 0.0f);
    CHECK_FALSE(test.axis.motor_.is_armed_);
    CHECK(test.axis.motor_.current_control_.motor_audio_loop_ == nullptr);
}

TEST_CASE("signal injection: four routes and target-specific bounds") {
    using signal_injection::Target;
    const auto id = signal_injection::route(Target::id_current, 0.05f, 0.006f);
    const auto iq = signal_injection::route(Target::iq_current, 0.05f, 0.006f);
    const auto vd = signal_injection::route(Target::vd_voltage, 0.006f, 1.0f);
    const auto vq = signal_injection::route(Target::vq_voltage, 0.006f, 1.0f);
    CHECK(id.id == 0.05f); CHECK(id.iq == 0.0f);
    CHECK(id.vd == 0.006f); CHECK(id.vq == 0.0f);
    CHECK(iq.id == 0.0f); CHECK(iq.iq == 0.05f);
    CHECK(iq.vd == 0.0f); CHECK(iq.vq == 0.006f);
    CHECK(vd.id == 0.0f); CHECK(vd.iq == 0.0f);
    CHECK(vd.vd == 0.006f); CHECK(vd.vq == 0.0f);
    CHECK(vq.id == 0.0f); CHECK(vq.iq == 0.0f);
    CHECK(vq.vd == 0.0f); CHECK(vq.vq == 0.006f);

    Session test;
    CHECK_FALSE(test.axis.audio.start_injection(4, 80.0f, 0.05f, 0.1f));
    CHECK_FALSE(test.axis.audio.start_injection(MotorAudio::TARGET_IQ_CURRENT, 80.0f, 0.10f, 0.1f));
    CHECK_FALSE(test.axis.audio.start_injection(MotorAudio::TARGET_VQ_VOLTAGE, 80.0f, 0.015f, 0.1f));
    CHECK(test.axis.audio.start_injection(MotorAudio::TARGET_VD_VOLTAGE, 80.0f, 0.005f, 0.1f));
    test.run([](Session& s, signal_injection::Feedback&) {
        if (s.armed_ticks > 10) {
            CHECK(s.axis.audio.get_target() == MotorAudio::TARGET_VD_VOLTAGE);
            CHECK(s.axis.audio.get_id_setpoint() == 0.0f);
            CHECK(s.axis.audio.get_iq_setpoint() == 0.0f);
        }
    });
    CHECK(test.axis.audio.get_status() == MotorAudio::STATUS_COMPLETED);
}

TEST_CASE("signal injection: a bipolar tracking error eventually stops the tone") {
    signal_injection::Monitor monitor;
    auto fault = signal_injection::FeedbackFault::none;
    for (unsigned tick = 0; tick < 160 && fault == signal_injection::FeedbackFault::none; ++tick) {
        signal_injection::Feedback feedback;
        feedback.id = tick % 2 == 0 ? 0.10f : -0.07f;
        fault = monitor.check(signal_injection::Target::id_current, feedback, 0.0f, 0.05f, 1.0f, 40);
    }
    CHECK(fault == signal_injection::FeedbackFault::tracking);
}

TEST_CASE("signal injection: pitch range and independent voltage-mode guards") {
    using signal_injection::Target;
    CHECK(signal_injection::voltage_frequency_limit(8000.0f, 0.115f, 15.49e-6f) == 500.0f);
    CHECK(signal_injection::voltage_frequency_limit(8000.0f, 0.115f, 1.0e-3f) ==
          doctest::Approx(0.115 / (6.283185307 * 1.0e-3)));
    Session test;
    CHECK_FALSE(test.axis.audio.start_injection(MotorAudio::TARGET_IQ_CURRENT, 330.0f, 0.05f, 0.2f));
    CHECK(test.axis.audio.start_injection(MotorAudio::TARGET_VQ_VOLTAGE, 330.0f, 0.006f, 0.2f));
    CHECK(test.axis.audio.get_maximum_iq_frequency() == doctest::Approx(2000.0));
    CHECK(signal_injection::iq_frequency_limit(8000.0f, 600.0f, 0.115f, 15.49e-6f) ==
          doctest::Approx(3000.0f / signal_injection::two_pi));
    CHECK(signal_injection::iq_frequency_limit(8000.0f, 1300.0f, 0.115f, 100.e-6f) ==
          doctest::Approx(0.115f / (signal_injection::two_pi * 100.e-6f)));
    Session bright;
    CHECK(bright.axis.audio.start_injection(MotorAudio::TARGET_IQ_CURRENT, 391.996f, 0.020f, 0.2f));
    Session treble;
    CHECK_FALSE(treble.axis.audio.start_injection(MotorAudio::TARGET_IQ_CURRENT, 987.77f, 0.021f, 0.2f));
    CHECK_FALSE(treble.axis.audio.start_injection(MotorAudio::TARGET_IQ_CURRENT, 1001.0f, 0.020f, 0.2f));
    CHECK(treble.axis.audio.start_injection(MotorAudio::TARGET_IQ_CURRENT, 987.77f, 0.020f, 0.2f));
    Session octave;
    CHECK_FALSE(octave.axis.audio.start_injection(MotorAudio::TARGET_IQ_CURRENT, 1975.54f, 0.011f, 0.2f));
    CHECK_FALSE(octave.axis.audio.start_injection(MotorAudio::TARGET_IQ_CURRENT, 2001.0f, 0.010f, 0.2f));
    CHECK(octave.axis.audio.start_injection(MotorAudio::TARGET_IQ_CURRENT, 1975.54f, 0.010f, 0.2f));
    signal_injection::CurrentLoop loop;
    loop.target = Target::vq_voltage;
    loop.direct_current_limit = 0.12f;
    loop.direct_vector_peak_limit = 0.30f;
    CHECK(loop.valid_direct_current(0.25f, 0.02f));  // isolated orthogonal spike
    CHECK_FALSE(loop.valid_direct_current(0.0f, 0.121f));
    CHECK_FALSE(loop.valid_direct_current(0.301f, 0.0f));
    bool accepted = true;
    for (int sample = 0; sample < 128 && accepted; ++sample) {
        accepted = loop.valid_direct_current(0.15f, 0.0f);
    }
    CHECK_FALSE(accepted);  // sustained orthogonal current still trips
}

TEST_CASE("signal injection: sampled winding feedforward tracks a near 2 kHz tone") {
    constexpr float resistance = 0.11495f;
    constexpr float inductance = 15.49e-6f;
    constexpr float period = 1.0f / 8000.0f;
    const float a = std::exp(-resistance * period / inductance);
    const float slope = signal_injection::sampled_winding_slope(resistance, inductance, period);
    float current = 0.0f;
    float previous = 0.0f;
    for (int sample = 1; sample <= 320; ++sample) {
        const float target = 0.01f * std::sin(sample * period * signal_injection::two_pi * 1975.54f);
        const float voltage = resistance * target + slope * (target - previous);
        current = a * current + (1.0f - a) * voltage / resistance;
        CHECK(std::abs(current - target) < 1.0e-6f);
        previous = target;
    }
}
