#include "odrive_main.h"
#include "motor_audio.hpp"

static_assert(static_cast<int>(signal_injection::Target::id_current) == MotorAudio::TARGET_ID_CURRENT &&
              static_cast<int>(signal_injection::Target::iq_current) == MotorAudio::TARGET_IQ_CURRENT &&
              static_cast<int>(signal_injection::Target::vd_voltage) == MotorAudio::TARGET_VD_VOLTAGE &&
              static_cast<int>(signal_injection::Target::vq_voltage) == MotorAudio::TARGET_VQ_VOLTAGE);

bool MotorAudio::encoder_ready() const {
    const auto& encoder = axis_.encoder_;
    return !axis_.config_.enable_sensorless_mode && encoder.is_ready_ &&
           encoder.mode_ == Encoder::MODE_INCREMENTAL && encoder.config_.mode == Encoder::MODE_INCREMENTAL &&
           encoder.config_.cpr >= 1024 &&
           (encoder.config_.direction == 1 || encoder.config_.direction == -1) &&
           std::isfinite(encoder.config_.phase_offset_float);
}

MotorAudio::Error MotorAudio::check_axis() const {
    if (axis_.error_ & Axis::ERROR_WATCHDOG_TIMER_EXPIRED) {
        return ERROR_WATCHDOG;
    }
    if (axis_.motor_.error_ & Motor::ERROR_CURRENT_LIMIT_VIOLATION) {
        return ERROR_OVER_CURRENT;
    }
    if (odrv.error_ != ODrive::ERROR_NONE || axis_.error_ != Axis::ERROR_NONE ||
        axis_.motor_.error_ != Motor::ERROR_NONE ||
        (axis_.min_endstop_.config_.enabled && axis_.min_endstop_.get_state()) ||
        (axis_.max_endstop_.config_.enabled && axis_.max_endstop_.get_state())) {
        return ERROR_AXIS_FAULT;
    }
    if (!encoder_ready() || axis_.encoder_.error_ != Encoder::ERROR_NONE) {
        return ERROR_ENCODER;
    }
    if (!axis_.motor_.current_meas_.has_value()) {
        return ERROR_CURRENT_FEEDBACK;
    }
    if (!axis_.motor_.is_calibrated_ || axis_.motor_.config_.motor_type != Motor::MOTOR_TYPE_HIGH_CURRENT ||
        !axis_.motor_.current_control_.pi_gains_.has_value() ||
        axis_.motor_.config_.pole_pairs <= 0) {
        return ERROR_MOTOR_NOT_READY;
    }
    const auto [kp, ki] = *axis_.motor_.current_control_.pi_gains_;
    if (!(std::isfinite(kp) && kp > 0.0f && std::isfinite(ki) && ki > 0.0f)) {
        return ERROR_MOTOR_NOT_READY;
    }
    const auto brake_pin = axis_.mechanical_brake_.config_.gpio_num;
    if (brake_pin >= GPIO_COUNT || odrv.config_.gpio_modes[brake_pin] == ODriveIntf::GPIO_MODE_MECH_BRAKE) {
        return ERROR_MOTOR_NOT_READY;
    }
    if (!(std::isfinite(vbus_voltage) && vbus_voltage > 0.0f &&
          vbus_voltage >= odrv.config_.dc_bus_undervoltage_trip_level &&
          vbus_voltage <= odrv.config_.dc_bus_overvoltage_trip_level)) {
        return ERROR_VOLTAGE;
    }
    return ERROR_NONE;
}

float MotorAudio::get_maximum_frequency() const {
    return signal_injection::frequency_limit(current_meas_hz,
                                        axis_.motor_.config_.current_control_bandwidth);
}

float MotorAudio::get_maximum_voltage_frequency() const {
    const auto& config = axis_.motor_.config_;
    return signal_injection::voltage_frequency_limit(current_meas_hz, config.phase_resistance,
                                                       config.phase_inductance);
}

float MotorAudio::get_maximum_iq_frequency() const {
    const auto& config = axis_.motor_.config_;
    // The additional octave uses sampled winding feedforward and a smaller
    // current request. Leave at least four control samples per tone cycle.
    return std::max(get_maximum_frequency(), 2.0f * signal_injection::iq_frequency_limit(
        current_meas_hz, config.current_control_bandwidth, config.phase_resistance,
        config.phase_inductance));
}

bool MotorAudio::extended_pitch_iq(signal_injection::Request request) const {
    const float standard_limit = std::max(get_maximum_frequency(), 0.5f * get_maximum_iq_frequency());
    return request.target == signal_injection::Target::iq_current && request.frequency > standard_limit;
}

float MotorAudio::frequency_limit(signal_injection::Target target) const {
    if (target == signal_injection::Target::iq_current) {
        return get_maximum_iq_frequency();
    }
    return signal_injection::is_voltage(target) ? get_maximum_voltage_frequency() : get_maximum_frequency();
}

bool MotorAudio::high_pitch_iq(signal_injection::Request request) const {
    return request.target == signal_injection::Target::iq_current &&
           request.frequency > get_maximum_frequency();
}

bool MotorAudio::start(float frequency, float amplitude, float duration) {
    return start_injection(TARGET_ID_CURRENT, frequency, amplitude, duration);
}

bool MotorAudio::start_injection(uint32_t target, float frequency, float amplitude, float duration) {
    CRITICAL_SECTION() {
        if (axis_.current_state_ != Axis::AXIS_STATE_IDLE ||
            axis_.requested_state_ != Axis::AXIS_STATE_UNDEFINED ||
            axis_.motor_.is_armed_ || status_ == STATUS_QUEUED) {
            request_error_ = ERROR_BUSY;
            return false;
        }

        if (target > TARGET_VQ_VOLTAGE) {
            request_error_ = ERROR_INVALID_PARAMETER;
            return false;
        }
        const signal_injection::Request request{frequency, amplitude, duration,
                                                static_cast<signal_injection::Target>(target)};
        const bool bad_iq_peak = request.target == signal_injection::Target::iq_current &&
            request.amplitude > signal_injection::iq_peak_limit(frequency,
                axis_.motor_.config_.current_control_bandwidth, current_meas_hz, extended_pitch_iq(request));
        if (!signal_injection::valid_request(request, frequency_limit(request.target)) || bad_iq_peak) {
            request_error_ = ERROR_INVALID_PARAMETER;
            return false;
        }
        request_error_ = check_axis();
        if (request_error_ != ERROR_NONE) {
            return false;
        }
        const auto& config = axis_.motor_.config_;
        if (!(std::isfinite(config.phase_resistance) && config.phase_resistance > 0.0f &&
              std::isfinite(config.phase_inductance) && config.phase_inductance > 0.0f)) {
            request_error_ = ERROR_MOTOR_NOT_READY;
            return false;
        }

        request_ = request;
        stop_requested_ = false;
        error_ = ERROR_NONE;
        stop_reason_ = STOP_REASON_NONE;
        signal_ = {};
        telemetry_ = {};
        current_limited_ = voltage_limited_ = false;
        max_update_ticks_ = 0;
        status_ = STATUS_QUEUED;
        axis_.requested_state_ = Axis::AXIS_STATE_MOTOR_AUDIO;
        return true;
    }
    return false;
}

bool MotorAudio::stop() {
    CRITICAL_SECTION() {
        if (status_ == STATUS_QUEUED || status_ == STATUS_QUALIFYING ||
            status_ == STATUS_READY || get_is_playing()) {
            stop_requested_ = true;
            return true;
        }
    }
    return false;
}

void MotorAudio::cancel_queued() {
    CRITICAL_SECTION() {
        if (status_ == STATUS_QUEUED) {
            finish(STATUS_STOPPED, STOP_REASON_STATE_CHANGED);
        }
    }
}

bool MotorAudio::get_is_playing() const {
    const auto status = status_;
    return status == STATUS_PLAYING || status == STATUS_STOPPING;
}

float MotorAudio::get_elapsed_time() const {
    return static_cast<float>(signal_.ticks) * current_meas_period;
}

float MotorAudio::get_actual_frequency() const {
    CRITICAL_SECTION() {
        return get_is_playing() ? request_.frequency : 0.0f;
    }
    return 0.0f;
}

float MotorAudio::get_actual_amplitude() const { return signal_.amplitude; }
float MotorAudio::get_phase() const { return signal_.phase; }
float MotorAudio::get_id_setpoint() const { return idq_.first; }
uint32_t MotorAudio::get_trace_samples() const { return odrv.oscilloscope_.manual_rows(axis_.axis_num_); }

void MotorAudio::finish(Status status, StopReason reason, Error error) {
    signal_.clear_output();
    idq_ = {0.0f, 0.0f};
    feedforward_voltage_ = {0.0f, 0.0f};
    stop_reason_ = reason;
    error_ = error;
    status_ = status;
}

void MotorAudio::fault(Error error) {
    axis_.motor_.disarm();
    finish(STATUS_FAULT, STOP_REASON_FAULT, error);
}

bool MotorAudio::run() {
    auto& motor = axis_.motor_;
    auto& foc = motor.current_control_;
    bool extended_pitch;
    CRITICAL_SECTION() {
        // An AxisState write alone cannot authorize an audio session.
        if (status_ != STATUS_QUEUED) {
            request_error_ = ERROR_NOT_REQUESTED;
            return false;
        }

        Error ready = check_axis();
        if (ready != ERROR_NONE || motor.is_armed_) {
            finish(STATUS_FAULT, STOP_REASON_FAULT, ready == ERROR_NONE ? ERROR_BUSY : ready);
            return false;
        }

        const auto& encoder = axis_.encoder_;
        cpr_ = encoder.config_.cpr;
        direction_ = encoder.config_.direction;
        offset_ = encoder.config_.phase_offset;
        offset_fraction_ = encoder.config_.phase_offset_float;
        resistance_ = motor.config_.phase_resistance;
        inductance_ = motor.config_.phase_inductance;
        bandwidth_ = motor.config_.current_control_bandwidth;
        pole_pairs_ = motor.config_.pole_pairs;
        const auto target = request_.target;
        high_pitch_iq_ = high_pitch_iq(request_);
        extended_pitch = extended_pitch_iq(request_);
        volts_per_amp_ = resistance_ + signal_injection::two_pi * request_.frequency * inductance_;
        const float requested_voltage = signal_injection::is_voltage(target)
            ? request_.amplitude : request_.amplitude * volts_per_amp_;
        const bool bad_iq_peak = target == signal_injection::Target::iq_current &&
            request_.amplitude > signal_injection::iq_peak_limit(
                request_.frequency, bandwidth_, current_meas_hz, extended_pitch);
        if (!signal_injection::valid_request(request_, frequency_limit(target)) || bad_iq_peak ||
            !(std::isfinite(resistance_) && resistance_ > 0.0f &&
              std::isfinite(inductance_) && inductance_ > 0.0f) ||
            requested_voltage > signal_injection::voltage_fraction * vbus_voltage ||
            signal_injection::amplitude_limit(target, motor.effective_current_lim_, vbus_voltage,
                    resistance_, volts_per_amp_) < signal_injection::minimum_amplitude(target)) {
            finish(STATUS_FAULT, STOP_REASON_FAULT, ERROR_LIMIT);
            return false;
        }
        start_count_ = static_cast<uint32_t>(encoder.shadow_count_);
        movement_limit_ = static_cast<uint32_t>(cpr_ / 200); // 0.005 mechanical turns
        telemetry_ = {};
        current_loop_ = {};
        current_loop_.target = target;
        monitor_ = {};
        signal_.start(request_, current_meas_period);
        idq_ = {0.0f, 0.0f};
        feedforward_voltage_ = {0.0f, 0.0f};
        stationary_ticks_ = lost_feedback_ticks_ = 0;
        current_limited_ = voltage_limited_ = false;
        shaft_velocity_ = 0.0f;

        foc.enable_current_control_src_ = true;
        foc.Idq_setpoint_src_.connect_to(&idq_);
        foc.Vdq_setpoint_src_.connect_to(&feedforward_voltage_);
        foc.phase_src_.connect_to(&axis_.encoder_.phase_);
        foc.phase_vel_src_.connect_to(&axis_.encoder_.phase_vel_);
        axis_.watchdog_feed();
        status_ = STATUS_QUALIFYING;
    }

    // Set up the coefficient in the axis thread while the bridge is disarmed.
    feedforward_slope_ = extended_pitch
        ? signal_injection::sampled_winding_slope(resistance_, inductance_, current_meas_period)
        : inductance_ / current_meas_period;
    axis_.set_step_dir_active(false);
    while (status_ == STATUS_QUALIFYING || status_ == STATUS_READY || get_is_playing()) {
        if (status_ == STATUS_READY) {
            CRITICAL_SECTION() {
                if (status_ == STATUS_READY && !stop_requested_ &&
                    axis_.requested_state_ == Axis::AXIS_STATE_UNDEFINED) {
                    const Error ready = check_axis();
                    if (ready != ERROR_NONE) {
                        fault(ready);
                    } else {
                        motor.arm(&foc);
                        if (motor.is_armed_) {
                            odrv.oscilloscope_.begin_manual(axis_.axis_num_);
                            foc.motor_audio_loop_ = &current_loop_;
                            status_ = STATUS_PLAYING;
                        } else {
                            fault(ERROR_AXIS_FAULT);
                        }
                    }
                }
            }
        }
        osDelay(1);
    }

    motor.disarm();
    CRITICAL_SECTION() {
        foc.motor_audio_loop_ = nullptr;
        foc.Idq_setpoint_src_.connect_to(&motor.Idq_setpoint_);
        foc.Vdq_setpoint_src_.connect_to(&motor.Vdq_setpoint_);
        // Audio exit always returns through IDLE. A request that interrupts the
        // session is never allowed to arm a different control law implicitly.
        axis_.requested_state_ = Axis::AXIS_STATE_UNDEFINED;
    }
    return axis_.check_for_errors();
}

void MotorAudio::update() {
    const auto status = status_;
    const bool qualifying = status == STATUS_QUALIFYING || status == STATUS_READY;
    if (!qualifying && !get_is_playing()) {
        return;
    }

    const Error ready = check_axis();
    if (ready != ERROR_NONE) {
        fault(ready);
        return;
    }
    if (axis_.requested_state_ != Axis::AXIS_STATE_UNDEFINED) {
        axis_.motor_.disarm();
        finish(STATUS_STOPPED, STOP_REASON_STATE_CHANGED);
        return;
    }
    if (qualifying && stop_requested_) {
        finish(STATUS_STOPPED, STOP_REASON_REQUESTED);
        return;
    }

    auto& encoder = axis_.encoder_;
    const auto& config = axis_.motor_.config_;
    if (encoder.config_.cpr != cpr_ || encoder.config_.direction != direction_ ||
        encoder.config_.phase_offset != offset_ || encoder.config_.phase_offset_float != offset_fraction_ ||
        config.phase_resistance != resistance_ || config.phase_inductance != inductance_ ||
        config.current_control_bandwidth != bandwidth_ || config.pole_pairs != pole_pairs_) {
        fault(ERROR_CONFIG_CHANGED);
        return;
    }

    const auto speed = encoder.vel_estimate_.present();
    const auto angle = encoder.phase_.present();
    const auto phase_speed = encoder.phase_vel_.present();
    if (!speed || !angle || !phase_speed || !std::isfinite(*speed) ||
        !std::isfinite(*angle) || !std::isfinite(*phase_speed)) {
        fault(ERROR_ENCODER);
        return;
    }
    shaft_velocity_ = *speed;
    if (std::abs(*speed) > (qualifying ? 0.04f : 0.10f) ||
        signal_injection::moved(start_count_, static_cast<uint32_t>(encoder.shadow_count_), movement_limit_)) {
        fault(ERROR_MOVEMENT);
        return;
    }

    const float current_limit = axis_.motor_.effective_current_lim_;
    const auto target = request_.target;
    const bool direct_voltage = signal_injection::is_voltage(target);
    const float cap = signal_injection::amplitude_limit(target, current_limit, vbus_voltage,
                                                       resistance_, volts_per_amp_);
    if (cap < signal_injection::minimum_amplitude(target)) {
        fault(ERROR_LIMIT);
        return;
    }
    const float requested_current = direct_voltage ? request_.amplitude / resistance_ : request_.amplitude;
    const float requested_voltage = direct_voltage ? request_.amplitude : request_.amplitude * volts_per_amp_;
    current_limited_ = requested_current > signal_injection::current_fraction * current_limit;
    voltage_limited_ = requested_voltage > vbus_voltage * signal_injection::voltage_fraction;
    if (direct_voltage) {
        // The FOC applies this independent vector limit on its own raw sample
        // before returning any duty. This also follows thermal derating.
        current_loop_.direct_current_limit = std::min(signal_injection::current_fraction * current_limit,
            signal_injection::is_q_axis(target) ? 0.12f : 0.20f);
        current_loop_.direct_vector_peak_limit = std::min(current_limit, 0.30f);
    }
    if (qualifying) {
        if (++stationary_ticks_ >= static_cast<uint32_t>(current_meas_hz / 10)) {
            status_ = STATUS_READY;
        }
        return;
    }

    if (!axis_.motor_.is_armed_) {
        fault(ERROR_AXIS_FAULT);
        return;
    }
    auto& feedback = current_loop_.feedback;
    const float previous_reference = signal_.reference;
    if (feedback.valid) {
        telemetry_ = feedback;
        feedback.valid = false;
        odrv.oscilloscope_.store_manual(axis_.axis_num_, {previous_reference, telemetry_.id,
            telemetry_.iq, telemetry_.vd, telemetry_.vq, signal_.phase});
        lost_feedback_ticks_ = 0;
        // The high-pitch current path keeps the raw Iq and tracking checks
        // and also limits instantaneous current on the full dq vector.
        const float monitored_limit = high_pitch_iq_ ? std::min(current_limit, 0.30f) : current_limit;
        switch (monitor_.check(target, telemetry_, signal_.reference, std::min(request_.amplitude, cap),
                              monitored_limit, static_cast<uint32_t>(current_meas_hz / 200))) {
            case signal_injection::FeedbackFault::over_current: fault(ERROR_OVER_CURRENT); return;
            case signal_injection::FeedbackFault::unexpected_iq: fault(ERROR_UNEXPECTED_IQ); return;
            case signal_injection::FeedbackFault::unexpected_id: fault(ERROR_UNEXPECTED_ORTHOGONAL_CURRENT); return;
            case signal_injection::FeedbackFault::tracking: fault(ERROR_TRACKING); return;
            case signal_injection::FeedbackFault::saturation: fault(ERROR_SATURATION); return;
            case signal_injection::FeedbackFault::none: break;
        }
    } else if (++lost_feedback_ticks_ > 8) {
        fault(ERROR_CURRENT_FEEDBACK);
        return;
    }
    const bool stopping = stop_requested_;
    if (stopping) {
        status_ = STATUS_STOPPING;
    }
    if (!signal_.tick(cap, stopping, our_arm_sin_f32)) {
        axis_.motor_.disarm();
        finish(stopping ? STATUS_STOPPED : STATUS_COMPLETED,
               stopping ? STOP_REASON_REQUESTED : STOP_REASON_DURATION);
        return;
    }
    // At standstill the winding plant is R + Ls. Feed forward the reference
    // voltage so that the low-gain correction does not have to build the tone.
    const float feedforward = direct_voltage ? 0.0f : resistance_ * signal_.reference +
        feedforward_slope_ * (signal_.reference - previous_reference);
    const auto cmd = signal_injection::route(target, signal_.reference, feedforward);
    idq_ = {cmd.id, cmd.iq};
    feedforward_voltage_ = {cmd.vd, cmd.vq};
}
