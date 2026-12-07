
#include "open_loop_controller.hpp"
#include <board.h>

/**
 * @brief 开环控制器的周期更新：按设定的斜率把给定值斜坡化，并积分出相位。
 *
 * 开环模式不依赖编码器反馈，常用于调试和参数辨识，也可在没有编码器时
 * 按设定速度旋转磁场来驱动电机。数据流是：上一拍输出 -> 按 max_*_ramp 限速
 * 逼近目标 -> 输出 Idq/Vdq 给定与相位，供 FOC 使用。
 */
void OpenLoopController::update(uint32_t timestamp) {
    auto [prev_Id, prev_Iq] = Idq_setpoint_.previous().value_or(float2D{0.0f, 0.0f});
    auto [prev_Vd, prev_Vq] = Vdq_setpoint_.previous().value_or(float2D{0.0f, 0.0f});
    float phase = phase_.previous().value_or(initial_phase_);
    float phase_vel = phase_vel_.previous().value_or(0.0f);

    (void)prev_Iq; // 未使用
    (void)prev_Vq; // 未使用

    // 与上一次调用的时间间隔 [s]，用来把“每秒允许的变化量”换算成本拍步长
    float dt = (float)(timestamp - timestamp_) / (float)TIM_1_8_CLOCK_HZ;
    
    // 电流给定按 max_current_ramp_ 斜坡逼近目标，避免阶跃电流冲击功率级；
    // 开环下只给 d 轴电流，Iq 恒为 0。
    Idq_setpoint_ = {
        std::clamp(target_current_, prev_Id - max_current_ramp_ * dt, prev_Id + max_current_ramp_ * dt),
        0.0f
    };
    // 电压给定同样按斜率限幅（云台电机等电压控制场景使用），Vq 恒为 0。
    Vdq_setpoint_ = {
        std::clamp(target_voltage_, prev_Vd - max_voltage_ramp_ * dt, prev_Vd + max_voltage_ramp_ * dt),
        0.0f
    };
    
    // 转速先斜坡化，再积分成相位；wrap_pm_pi 把相位卷绕到以 0 为中心的一个周期内，避免数值无限增长
    phase_vel = std::clamp(target_vel_, phase_vel - max_phase_vel_ramp_ * dt, phase_vel + max_phase_vel_ramp_ * dt);
    phase_vel_ = phase_vel;
    phase_ = wrap_pm_pi(phase + phase_vel * dt);
    // 累计转过的总电角度（不做回绕），仅用于观测
    total_distance_ = total_distance_.previous().value_or(0.0f) + phase_vel * dt;
    timestamp_ = timestamp; // 作为下一拍 dt 的基准
}
