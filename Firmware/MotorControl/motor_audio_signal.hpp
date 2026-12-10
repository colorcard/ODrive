#ifndef MOTOR_AUDIO_SIGNAL_HPP
#define MOTOR_AUDIO_SIGNAL_HPP

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace motor_audio {

constexpr float two_pi = 6.283185307179586f;
constexpr float min_frequency = 20.0f;
constexpr float min_amplitude = 0.01f;
constexpr float max_amplitude = 0.20f;
constexpr float min_duration = 0.05f;
constexpr float max_duration = 3.0f;
constexpr float fade_time = 0.020f;
constexpr float current_fraction = 0.25f;
// Half of the FOC linear voltage-vector allowance (0.8 * Vbus / sqrt(3)).
constexpr float voltage_fraction = 0.230940108f;

inline float frequency_limit(float sample_rate, float bandwidth) {
    if (!(std::isfinite(bandwidth) && bandwidth > 0.0f)) {
        return 0.0f;
    }
    return std::min(sample_rate / 16.0f, 0.5f * bandwidth / two_pi);
}

struct Request {
    float frequency;
    float amplitude;
    float duration;
};

inline bool valid_request(Request request, float max_frequency) {
    return std::isfinite(max_frequency) &&
           request.frequency >= min_frequency && request.frequency <= max_frequency &&
           request.amplitude >= min_amplitude && request.amplitude <= max_amplitude &&
           request.duration >= min_duration && request.duration <= max_duration;
}

inline float amplitude_limit(float effective_current_limit, float bus_voltage,
                             float volts_per_amp) {
    if (!(std::isfinite(effective_current_limit) && effective_current_limit > 0.0f &&
          std::isfinite(bus_voltage) && bus_voltage > 0.0f &&
          std::isfinite(volts_per_amp) && volts_per_amp > 0.0f)) {
        return 0.0f;
    }
    return std::min({max_amplitude, current_fraction * effective_current_limit,
                     voltage_fraction * bus_voltage / volts_per_amp});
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

enum class FeedbackFault { none, over_current, unexpected_iq, tracking, saturation };

class Monitor {
public:
    FeedbackFault check(const Feedback& feedback, float previous_reference,
                        float requested_amplitude, float current_limit, uint32_t debounce) {
        if (!(std::isfinite(feedback.id) && std::isfinite(feedback.iq)) ||
            feedback.id * feedback.id + feedback.iq * feedback.iq > current_limit * current_limit) {
            return FeedbackFault::over_current;
        }
        if (std::abs(feedback.iq) > 0.15f ||
            exceeded(iq_ticks_, std::abs(feedback.iq) > 0.03f + 0.35f * requested_amplitude, debounce)) {
            return FeedbackFault::unexpected_iq;
        }
        if (exceeded(tracking_ticks_, std::abs(feedback.id - previous_reference) >
                     0.04f + 0.65f * requested_amplitude, debounce)) {
            return FeedbackFault::tracking;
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

    uint32_t iq_ticks_ = 0;
    uint32_t tracking_ticks_ = 0;
    uint32_t saturation_ticks_ = 0;
};

} // namespace motor_audio

#endif
