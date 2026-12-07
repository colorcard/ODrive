#ifndef __SENSORLESS_ESTIMATOR_HPP
#define __SENSORLESS_ESTIMATOR_HPP

#include "component.hpp"

// 无感估计器：用施加的相电压和实测相电流构造磁链观测器，观测永磁体磁链矢量，
// 再用 PLL 从中提取转子电相位与电角速度。
// 低速时反电动势过小、观测器无法可靠收敛，因此闭环启动前先由
// open_loop_controller 做 lockin 开环升速（见 Axis::start_closed_loop_control），
// 升速结束后才把控制环切到本估计器。
class SensorlessEstimator : public ODriveIntf::SensorlessEstimatorIntf {
public:
    struct Config_t {
        float observer_gain = 1000.0f; // [rad/s]
        float pll_bandwidth = 1000.0f;  // [rad/s]
        float pm_flux_linkage = 1.58e-3f; // [V / (rad/s)]，可由 5.51328895422 / (极对数 × KV[rpm/V]) 估算
    };

    void reset();
    bool update();

    Axis* axis_ = nullptr; // 由 Axis 构造函数注入
    Config_t config_;

    // TODO: 通过协议暴露
    Error error_ = ERROR_NONE;
    float pll_pos_ = 0.0f;                      // [rad] PLL 内部相位，持续跟踪观测到的磁链角
    float flux_state_[2] = {0.0f, 0.0f};        // [Vs] α/β 轴定子磁链积分状态
    float V_alpha_beta_memory_[2] = {0.0f, 0.0f}; // [V] 上一周期实际施加的 α/β 电压

    OutputPort<float> phase_ = 0.0f;                   // [rad] 估计的转子电相位
    OutputPort<float> phase_vel_ = 0.0f;               // [rad/s] 估计的电角速度
    OutputPort<float> vel_estimate_ = 0.0f;            // [turns/s] 估计的机械速度
};

#endif /* __SENSORLESS_ESTIMATOR_HPP */
