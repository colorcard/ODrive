#ifndef __ACIM_ESTIMATOR_HPP
#define __ACIM_ESTIMATOR_HPP

#include <component.hpp>
#include <cmath>
#include <autogen/interfaces.hpp>

// 异步电机（ACIM）估计器：由转子电相位/电角速度和 dq 电流估计转子磁链，
// 再根据磁链与 Iq 计算滑差，把转子相位超前成定子磁场相位。
// 输出 stator_phase_ / stator_phase_vel_ 供电流控制的 Park 变换使用。
class AcimEstimator : public ComponentBase {
public:
    struct Config_t {
        float slip_velocity = 14.706f; // 电角速度 rad/s，等于 1/rotor_tau（转子时间常数倒数）
    };

    void update(uint32_t timestamp) final;

    // 配置
    Config_t config_;

    // 输入
    InputPort<float> rotor_phase_src_;
    InputPort<float> rotor_phase_vel_src_;
    InputPort<float2D> idq_src_;

    // 状态变量
    bool active_ = false;
    uint32_t last_timestamp_ = 0;
    float rotor_flux_ = 0.0f; // [A] 归一化转子磁链，按跟踪 Id 的电流单位表示
    float phase_offset_ = 0.0f; // 滑差累计相位（原注释单位 [A] 疑似笔误，待确认）

    // 输出
    OutputPort<float> slip_vel_ = 0.0f; // [rad/s] 电角速度，估计的滑差
    OutputPort<float> stator_phase_vel_ = 0.0f; // [rad/s] 转子磁链角速度估计（转子电角速度 + 滑差）
    OutputPort<float> stator_phase_ = 0.0f; // [rad] 定子磁场/转子磁链相位角估计
};

#endif // __ACIM_ESTIMATOR_HPP