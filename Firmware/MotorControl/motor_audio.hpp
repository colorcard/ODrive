#ifndef MOTOR_AUDIO_HPP
#define MOTOR_AUDIO_HPP

#include "signal_injection.hpp"

class Axis;

class MotorAudio : public ODriveIntf::MotorAudioIntf {
public:
    explicit MotorAudio(Axis& axis) : axis_(axis) {}

    bool start(float frequency, float amplitude, float duration);
    bool start_injection(uint32_t target, float frequency, float amplitude, float duration);
    bool stop();
    void cancel_queued();
    bool run();
    void update();

    bool get_is_playing() const;
    float get_elapsed_time() const;
    float get_actual_frequency() const;
    float get_actual_amplitude() const;
    float get_phase() const;
    float get_id_setpoint() const;
    float get_iq_setpoint() const { return idq_.second; }
    float get_injection_setpoint() const { return signal_.reference; }
    Target get_target() const { return static_cast<Target>(request_.target); }
    float get_maximum_frequency() const;
    float get_maximum_iq_frequency() const;
    float get_maximum_voltage_frequency() const;
    uint32_t get_trace_samples() const;
    Status get_status() const { return status_; }
    Error get_error() const { return error_; }
    Error get_request_error() const { return request_error_; }
    StopReason get_stop_reason() const { return stop_reason_; }

private:
    float frequency_limit(signal_injection::Target target) const;
    bool high_pitch_iq(signal_injection::Request request) const;
    volatile Status status_ = STATUS_IDLE;
    volatile Error error_ = ERROR_NONE;
    volatile Error request_error_ = ERROR_NONE;
    volatile StopReason stop_reason_ = STOP_REASON_NONE;

public:
    float shaft_velocity_ = 0.0f;
    bool current_limited_ = false;
    bool voltage_limited_ = false;
    uint32_t max_update_ticks_ = 0;
    signal_injection::Feedback telemetry_;

private:
    bool encoder_ready() const;
    bool extended_pitch_iq(signal_injection::Request request) const;
    Error check_axis() const;
    void finish(Status status, StopReason reason, Error error = ERROR_NONE);
    void fault(Error error);

    Axis& axis_;
    signal_injection::Request request_{};
    signal_injection::Signal signal_;
    signal_injection::Monitor monitor_;
    signal_injection::CurrentLoop current_loop_;
    float2D idq_{0.0f, 0.0f};
    float2D feedforward_voltage_{0.0f, 0.0f};
    volatile bool stop_requested_ = false;
    bool high_pitch_iq_ = false;
    uint32_t start_count_ = 0;
    uint32_t stationary_ticks_ = 0;
    uint32_t lost_feedback_ticks_ = 0;
    uint32_t movement_limit_ = 0;
    float resistance_ = 0.0f;
    float inductance_ = 0.0f;
    float bandwidth_ = 0.0f;
    float volts_per_amp_ = 0.0f;
    float feedforward_slope_ = 0.0f;
    int32_t cpr_ = 0;
    int32_t direction_ = 0;
    int32_t offset_ = 0;
    float offset_fraction_ = 0.0f;
    int32_t pole_pairs_ = 0;
};

#endif
