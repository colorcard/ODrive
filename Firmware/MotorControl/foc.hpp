#ifndef __FOC_HPP
#define __FOC_HPP

#include "phase_control_law.hpp"
#include "component.hpp"
#include "signal_injection.hpp"

/**
 * @brief 磁场定向控制器（FOC）。
 *
 * 可以运行在两种模式：
 *  - 电流控制模式：用 dq 轴电流 PI 调节，输出 dq 电压；
 *  - 电压控制模式：直接把 dq 电压给定换算成调制量（云台电机用）。
 *
 * 输入是 alpha/beta 相电流、母线电压、相位与相速度；输出是三相 PWM 占空比。
 */
class FieldOrientedController : public AlphaBetaFrameController, public ComponentBase {
public:
    void update(uint32_t timestamp) final;

    void reset() final;
    
    ODriveIntf::MotorIntf::Error on_measurement(
            std::optional<float> vbus_voltage,
            std::optional<float2D> Ialpha_beta,
            uint32_t input_timestamp) final;

    ODriveIntf::MotorIntf::Error get_alpha_beta_output(
            uint32_t output_timestamp,
            std::optional<float2D>* mod_alpha_beta,
            std::optional<float>* ibus) final;

    // 配置项：只在本控制器未激活时写入
    std::optional<float2D> pi_gains_; // [V/A, V/(A·s)] p_gain/i_gain，应在 R/L 测量完成后自动整定
    float I_measured_report_filter_k_ = 1.0f; // [0,1] Id/Iq 上报值的低通系数

    // 输入
    bool enable_current_control_src_ = false;
    InputPort<float2D> Idq_setpoint_src_;
    InputPort<float2D> Vdq_setpoint_src_;
    InputPort<float> phase_src_;
    InputPort<float> phase_vel_src_;

    // 以下值由 update() 原子性地写入，由中断上下文中的 get_alpha_beta_output() 读取。
    uint32_t ctrl_timestamp_; // [TIM1/8 tick] 控制更新时刻
    bool enable_current_control_ = false; // true：电流控制模式，用 I{dq}_setpoint；false：电压控制模式，用 V{dq}_setpoint
    std::optional<float2D> Idq_setpoint_; // [A] 仅在 enable_current_control_ == true 时使用
    std::optional<float2D> Vdq_setpoint_; // [V] 电压前馈项（或在电压控制模式下作为独立给定）
    std::optional<float> phase_; // [rad]
    std::optional<float> phase_vel_; // [rad/s]

    // 以下值（或其中一部分）在 on_measurement() 和 get_alpha_beta_output() 中更新
    uint32_t i_timestamp_; // [TIM1/8 tick] 电流采样时刻
    std::optional<float> vbus_voltage_measured_; // [V]
    std::optional<float2D> Ialpha_beta_measured_; // [A, A]
    float Id_measured_; // [A]
    float Iq_measured_; // [A]
    float v_current_control_integral_d_ = 0.0f; // [V] d 轴电流 PI 积分项
    float v_current_control_integral_q_ = 0.0f; // [V] q 轴电流 PI 积分项
    //float mod_to_V_ = 0.0f;
    //float mod_d_ = 0.0f;
    //float mod_q_ = 0.0f;
    //float ibus_ = 0.0f;
    float final_v_alpha_ = 0.0f; // [V] 最终施加的 alpha 轴电压
    float final_v_beta_ = 0.0f; // [V] 最终施加的 beta 轴电压
    float power_ = 0.0f; // [W] Vdq 与 Idq 的点积，估算电功率
    signal_injection::CurrentLoop* motor_audio_loop_ = nullptr; // Only connected in MotorAudio state.
};

#endif // __FOC_HPP
