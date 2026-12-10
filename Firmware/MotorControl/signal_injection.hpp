#ifndef SIGNAL_INJECTION_HPP
#define SIGNAL_INJECTION_HPP

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace signal_injection {

constexpr float two_pi = 6.283185307179586f;
constexpr float min_frequency = 20.0f;
constexpr float min_amplitude = 0.01f;
constexpr float max_amplitude = 0.20f;
constexpr float min_duration = 0.05f;
constexpr float max_duration = 3.0f;
constexpr float fade_time = 0.020f;
constexpr float max_high_pitch_iq = 0.025f;
constexpr float max_treble_iq = 0.020f;
constexpr float current_fraction = 0.25f;
// Half of the FOC linear voltage-vector allowance (0.8 * Vbus / sqrt(3)).
constexpr float voltage_fraction = 0.230940108f;

enum class Target { id_current, iq_current, vd_voltage, vq_voltage };

constexpr bool is_voltage(Target target) {
    return target == Target::vd_voltage || target == Target::vq_voltage;
}

constexpr bool is_q_axis(Target target) {
    return target == Target::iq_current || target == Target::vq_voltage;
}

constexpr float minimum_amplitude(Target target) {
    return is_voltage(target) ? 0.001f : min_amplitude;
}

constexpr float maximum_amplitude(Target target) {
    switch (target) {
        case Target::id_current: return max_amplitude;
        case Target::iq_current: return 0.06f;
        case Target::vd_voltage: return 0.020f;
        case Target::vq_voltage: return 0.010f;
    }
    return 0.0f;
}

inline float frequency_limit(float sample_rate, float bandwidth) {
    if (!(std::isfinite(bandwidth) && bandwidth > 0.0f)) {
        return 0.0f;
    }
    return std::min(sample_rate / 16.0f, 0.5f * bandwidth / two_pi);
}

inline float voltage_frequency_limit(float sample_rate, float resistance, float inductance) {
    if (!(std::isfinite(resistance) && resistance > 0.0f &&
          std::isfinite(inductance) && inductance > 0.0f)) {
        return 0.0f;
    }
    // Sample the voltage waveform at least 16 times per period and keep the
    // tone below the electrical R/L pole. The injected axis does not use PI.
    return std::min(sample_rate / 16.0f, resistance / (two_pi * inductance));
}

inline float iq_frequency_limit(float sample_rate, float bandwidth, float resistance, float inductance) {
    if (!(std::isfinite(bandwidth) && bandwidth > 0.0f &&
          std::isfinite(resistance) && resistance > 0.0f &&
          std::isfinite(inductance) && inductance > 0.0f)) {
        return 0.0f;
    }
    // Bounded, low-current feedforward extends the pitch range without
    // opening the q-axis current loop or increasing its feedback gain. Keep
    // at least eight ticks per period and stay below the winding R/L pole.
    return std::min({sample_rate / 8.0f, resistance / (two_pi * inductance),
                     5.0f * bandwidth / two_pi});
}

inline float iq_peak_limit(float frequency, float bandwidth, float sample_rate, bool extended_pitch) {
    if (extended_pitch) {
        return min_amplitude;
    }
    if (frequency > 2.0f * bandwidth / two_pi) {
        return max_treble_iq;
    }
    return frequency > frequency_limit(sample_rate, bandwidth) ? max_high_pitch_iq :
           maximum_amplitude(Target::iq_current);
}

inline float sampled_winding_slope(float resistance, float inductance, float period) {
    // With PWM voltage held for one sample, i[n+1] = a*i[n] + (1-a)*v[n]/R.
    // Invert this step using the current and previous reference samples.
    const float a = std::exp(-resistance * period / inductance);
    return resistance * (a / (1.0f - a));
}

struct Request {
    float frequency;
    float amplitude;
    float duration;
    Target target = Target::id_current;
};

inline bool valid_request(Request request, float max_frequency) {
    return std::isfinite(max_frequency) &&
           request.frequency >= min_frequency && request.frequency <= max_frequency &&
           request.amplitude >= minimum_amplitude(request.target) &&
           request.amplitude <= maximum_amplitude(request.target) &&
           request.duration >= min_duration && request.duration <= max_duration;
}

inline float amplitude_limit(Target target, float effective_current_limit, float bus_voltage,
                             float resistance, float volts_per_amp) {
    if (!(std::isfinite(effective_current_limit) && effective_current_limit > 0.0f &&
          std::isfinite(bus_voltage) && bus_voltage > 0.0f &&
          std::isfinite(volts_per_amp) && volts_per_amp > 0.0f)) {
        return 0.0f;
    }
    const float allowed_current = current_fraction * effective_current_limit;
    const float allowed_voltage = voltage_fraction * bus_voltage;
    if (is_voltage(target)) {
        return std::min({maximum_amplitude(target), allowed_current * resistance, allowed_voltage});
    }
    return std::min({maximum_amplitude(target), allowed_current, allowed_voltage / volts_per_amp});
}

struct Command { float id, iq, vd, vq; };

inline Command route(Target target, float reference, float feedforward) {
    switch (target) {
        case Target::id_current: return {reference, 0.0f, feedforward, 0.0f};
        case Target::iq_current: return {0.0f, reference, 0.0f, feedforward};
        case Target::vd_voltage: return {0.0f, 0.0f, reference, 0.0f};
        case Target::vq_voltage: return {0.0f, 0.0f, 0.0f, reference};
    }
    return {};
}

inline bool moved(uint32_t start, uint32_t current, uint32_t allowance) {
    const uint32_t delta = current - start;
    return delta > allowance && uint32_t{0} - delta > allowance;
}

// The axis thread configures a signal once. The control ISR owns all ticks.
class Signal {
public:
    void start(Request request, float period) {
        phase = amplitude = reference = 0.0f;
        ticks = 0;
        duration_ticks_ = static_cast<uint32_t>(std::ceil(request.duration / period));
        fade_ticks_ = static_cast<uint32_t>(std::ceil(fade_time / period));
        step_ = request.frequency * two_pi * period;
        amplitude_per_tick_ = request.amplitude / static_cast<float>(fade_ticks_);
        target_ = request.amplitude;
    }

    bool tick(float cap, bool stop, float (*sine)(float)) {
        if (stop || duration_ticks_ - ticks <= fade_ticks_) {
            amplitude = std::max(0.0f, amplitude - amplitude_per_tick_);
        } else {
            amplitude = std::min(target_, amplitude + amplitude_per_tick_);
        }
        // Thermal or hardware derating takes precedence over the envelope.
        amplitude = std::min(amplitude, cap);
        ++ticks;
        if (ticks >= duration_ticks_ || (stop && amplitude == 0.0f)) {
            amplitude = reference = 0.0f;
            return false;
        }
        phase += step_;
        if (phase >= two_pi) {
            phase -= two_pi;
        }
        reference = amplitude * sine(phase);
        return true;
    }

    void clear_output() {
        amplitude = reference = 0.0f;
    }

    uint32_t ticks = 0;
    float phase = 0.0f;
    float amplitude = 0.0f;
    float reference = 0.0f;

private:
    uint32_t duration_ticks_ = 0;
    uint32_t fade_ticks_ = 0;
    float step_ = 0.0f;
    float amplitude_per_tick_ = 0.0f;
    float target_ = 0.0f;
};

struct Feedback {
    float id = 0.0f;
    float iq = 0.0f;
    float vd = 0.0f;
    float vq = 0.0f;
    bool saturated = false;
    bool valid = false;
};

// An audio session owns this state. Raw feedback is still used by every
// protection check. Only the small-signal PI correction is conditioned.
struct CurrentLoop {
    Feedback feedback;
    Target target = Target::id_current;
    float direct_current_limit = 0.0f;
    float direct_vector_peak_limit = 0.0f;
    std::array<float, 3> pwm_remainder{};

    void condition(float& id_error, float& iq_error, float& kp, float& ki) {
        id_error_ += 0.25f * (id_error - id_error_);
        iq_error_ += 0.25f * (iq_error - iq_error_);
        id_error = id_error_;
        iq_error = iq_error_;
        kp *= 0.5f;
        ki *= 0.5f;
    }

    bool valid_direct_current(float id, float iq) {
        if (!(std::isfinite(id) && std::isfinite(iq) && direct_current_limit > 0.0f)) {
            return false;
        }
        const float injected_current = is_q_axis(target) ? iq : id;
        const float vector_energy = id * id + iq * iq;
        // Keep the injected-axis peak limit on raw samples. Also enforce the
        // same budget on vector RMS over ~4 ms, with an independent raw vector
        // ceiling for transients on either axis.
        vector_energy_ += (vector_energy - vector_energy_) * (1.0f / 32.0f);
        return std::abs(injected_current) <= direct_current_limit &&
               vector_energy <= direct_vector_peak_limit * direct_vector_peak_limit &&
               vector_energy_ <= direct_current_limit * direct_current_limit;
    }

    uint16_t quantize(size_t phase, float ideal_ticks, uint16_t period_ticks) {
        const float adjusted = ideal_ticks + pwm_remainder[phase];
        const auto ticks = static_cast<uint16_t>(std::clamp(adjusted + 0.5f, 0.0f,
                                                           static_cast<float>(period_ticks)));
        pwm_remainder[phase] = std::clamp(adjusted - static_cast<float>(ticks), -0.5f, 0.5f);
        return ticks;
    }

private:
    float id_error_ = 0.0f;
    float iq_error_ = 0.0f;
    float vector_energy_ = 0.0f;
};

enum class FeedbackFault { none, over_current, unexpected_iq, unexpected_id, tracking, saturation };

class Monitor {
public:
    FeedbackFault check(Target target, const Feedback& feedback, float previous_reference,
                        float requested_amplitude, float current_limit, uint32_t debounce) {
        if (!(std::isfinite(feedback.id) && std::isfinite(feedback.iq)) ||
            feedback.id * feedback.id + feedback.iq * feedback.iq > current_limit * current_limit) {
            return FeedbackFault::over_current;
        }
        if (std::abs(feedback.iq) > 0.15f) {
            return FeedbackFault::unexpected_iq;
        }
        const bool q_axis = is_q_axis(target);
        const float active_current = q_axis ? feedback.iq : feedback.id;
        const float orthogonal_current = q_axis ? feedback.id : feedback.iq;
        const float tolerance_scale = is_voltage(target) ? 0.0f : requested_amplitude;
        if (exceeded(orthogonal_ticks_, std::abs(orthogonal_current) >
                     0.03f + 0.35f * tolerance_scale, debounce)) {
            return q_axis ? FeedbackFault::unexpected_id : FeedbackFault::unexpected_iq;
        }
        if (!is_voltage(target)) {
            const float error = active_current - previous_reference;
            // A bipolar tracking error can repeatedly cross zero and evade a
            // consecutive-sample check. Monitor its energy over about 8 ms.
            tracking_energy_ += (error * error - tracking_energy_) * (1.0f / 64.0f);
            const float rms_limit = 0.065f + 0.25f * requested_amplitude;
            if (tracking_energy_ > rms_limit * rms_limit ||
                exceeded(tracking_ticks_, std::abs(error) > 0.04f + 0.65f * requested_amplitude, debounce)) {
                return FeedbackFault::tracking;
            }
        }
        if (exceeded(saturation_ticks_, feedback.saturated, debounce)) {
            return FeedbackFault::saturation;
        }
        return FeedbackFault::none;
    }

private:
    static bool exceeded(uint32_t& count, bool limit, uint32_t debounce) {
        count = limit ? count + 1 : 0;
        return count >= debounce;
    }

    uint32_t orthogonal_ticks_ = 0;
    uint32_t tracking_ticks_ = 0;
    uint32_t saturation_ticks_ = 0;
    float tracking_energy_ = 0.0f;
};

} // namespace signal_injection

#endif
