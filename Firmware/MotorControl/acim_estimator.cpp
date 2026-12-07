
#include "acim_estimator.hpp"
#include <board.h>

void AcimEstimator::update(uint32_t timestamp)  {
    std::optional<float> rotor_phase = rotor_phase_src_.present();
    std::optional<float> rotor_phase_vel = rotor_phase_vel_src_.present();
    std::optional<float2D> idq = idq_src_.present();

    if (!rotor_phase.has_value() || !rotor_phase_vel.has_value() || !idq.has_value()) {
        active_ = false;
        return;
    }

    auto [id, iq] = *idq;

    // 用硬件时间戳计算 dt，避免依赖固定控制周期
    float dt = (float)(timestamp - last_timestamp_) / (float)TIM_1_8_CLOCK_HZ;
    last_timestamp_ = timestamp;

    if (!active_) {
        // 输入（重新）有效后的这一拍只复位状态，不参与计算
        rotor_flux_ = 0.0f;
        phase_offset_ = 0.0f;
        active_ = true;
        return;
    }

    // 注意：电流指令真正作用到实际电流上要晚 1.5 个 PWM 周期；
    // 但转子时间常数通常很慢，这点延迟可以忽略，
    // 因此这里按“立即生效”来写，让代码更简洁。

    // rotor_flux_ 归一化到跟踪 Id 的 [A] 单位；转子电感未建模
    float dflux_by_dt = config_.slip_velocity * (id - rotor_flux_);
    rotor_flux_ += dflux_by_dt * dt;
    // 滑差与 Iq/磁链成正比
    float slip_velocity = config_.slip_velocity * (iq / rotor_flux_);
    // 分母（磁链）接近 0 时滑差会发散，做保护
    if (is_nan(slip_velocity) || (std::abs(slip_velocity) > 0.1f / dt)) {
        slip_velocity = 0.0f;
    }
    slip_vel_ = slip_velocity; // 仅用于上报/调试

    // 定子磁场角速度 = 转子电角速度 + 滑差
    stator_phase_vel_ = *rotor_phase_vel + slip_velocity;
    // 滑差角随时间的累计
    phase_offset_ = wrap_pm_pi(phase_offset_ + slip_velocity * dt);
    // 定子相位 = 转子电相位 + 滑差角
    stator_phase_ = wrap_pm_pi(*rotor_phase + phase_offset_);
}
