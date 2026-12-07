#ifndef __OPEN_LOOP_CONTROLLER_HPP
#define __OPEN_LOOP_CONTROLLER_HPP

#include "component.hpp"
#include <cmath>
#include <autogen/interfaces.hpp>

// 开环控制器：不读编码器，按设定的斜率生成 Idq/Vdq 给定和电角度相位。
// 常用于调试、辨识，或验证功率级接线。
class OpenLoopController : public ComponentBase {
public:
    void update(uint32_t timestamp) final;

    // 配置项（各给定值每秒允许的最大变化量）
    float max_current_ramp_ = INFINITY; // [A/s]
    float max_voltage_ramp_ = INFINITY; // [V/s]
    float max_phase_vel_ramp_ = INFINITY; // [rad/s^2]

    // 输入（目标值）
    float target_vel_ = 0.0f;
    float target_current_ = 0.0f;
    float target_voltage_ = 0.0f;
    float initial_phase_ = 0.0f;

    // 状态输出：斜坡化之后的实际给定与积分得到的相位
    uint32_t timestamp_ = 0;
    OutputPort<float2D> Idq_setpoint_ = {{0.0f, 0.0f}};
    OutputPort<float2D> Vdq_setpoint_ = {{0.0f, 0.0f}};
    OutputPort<float> phase_ = 0.0f;
    OutputPort<float> phase_vel_ = 0.0f;
    OutputPort<float> total_distance_ = 0.0f;
};

#endif // __OPEN_LOOP_CONTROLLER_HPP