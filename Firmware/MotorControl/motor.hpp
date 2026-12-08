#ifndef __MOTOR_HPP
#define __MOTOR_HPP

class Axis; // declared in axis.hpp
class Motor;

#include <board.h>
#include <autogen/interfaces.hpp>
#include "foc.hpp"

class Motor : public ODriveIntf::MotorIntf {
public:

    // 注意：对云台电机（gimbal）来说，所有 Nm 单位都改用 V 表示。
    // 例如：vel_gain 的单位是 [V/(turn/s)] 而不是 [Nm/(turn/s)]
    // 例如：current_lim 和 calibration_current 改为决定施加到电机上的最大电压。
    //
    // 电机参数与电流环（单位约定）：
    //   pole_pairs               极对数
    //   torque_constant          [N·m/A]（PMSM）/[N·m/A^2]（ACIM），约 8.27/KV
    //   phase_resistance         [Ω] 相电阻
    //   phase_inductance         [H] 相电感
    //   current_lim              [A] 相电流上限（不是电源输入电流）
    //   current_control_bandwidth [rad/s] 电流环带宽，决定 Kp/Ki
    //   requested_current_range  [A] 采样放大器量程
    struct Config_t {
        bool pre_calibrated = false; // 置为 true 表示下面这些值都已经有效，可跳过辨识
        int32_t pole_pairs = 7;
        float calibration_current = 10.0f;    // [A]
        float resistance_calib_max_voltage = 2.0f; // [V] - 若该电压不足以让 calibration_current 流过电机，需要调大
        float phase_inductance = 0.0f;        // 由 measure_phase_inductance 写入
        float phase_resistance = 0.0f;        // 由 measure_phase_resistance 写入
        float torque_constant = 0.04f;         // [Nm/A]（PM 电机）、[Nm/A^2]（异步电机），约等于 8.27/Kv
        MotorType motor_type = MOTOR_TYPE_HIGH_CURRENT;
        // 想确认 current_lim 最大能设到多少，请读取 max_allowed_current。
        // float current_lim = 70.0f; //[A]
        float current_lim = 10.0f;          //[A]
        float current_lim_margin = 8.0f;    // 允许超过 current_lim 的最大幅度（超过即视为故障）
        float torque_lim = std::numeric_limits<float>::infinity();           //[Nm]. 
        // 用于计算分流放大器增益的期望电流量程
        float requested_current_range = 60.0f; // [A]
        float current_control_bandwidth = 1000.0f;  // [rad/s]
        float inverter_temp_limit_lower = 100;
        float inverter_temp_limit_upper = 120;

        float acim_gain_min_flux = 10; // [A]
        float acim_autoflux_min_Id = 10; // [A]
        bool acim_autoflux_enable = false;
        float acim_autoflux_attack_gain = 10.0f;
        float acim_autoflux_decay_gain = 1.0f;
        
        bool R_wL_FF_enable = false; // 使能 R*I 和 w*L*I 两项电压前馈
        bool bEMF_FF_enable = false; // 使能反电动势前馈

        float I_bus_hard_min = -INFINITY;
        float I_bus_hard_max = INFINITY;
        float I_leak_max = 0.1f;

        float dc_calib_tau = 0.2f;

        // 自定义属性 setter：写入配置时顺带更新派生量
        Motor* parent = nullptr;
        void set_pre_calibrated(bool value) {
            pre_calibrated = value;
            parent->is_calibrated_ = parent->is_calibrated_ || parent->config_.pre_calibrated;
        }
        void set_phase_inductance(float value) { phase_inductance = value; parent->update_current_controller_gains(); }
        void set_phase_resistance(float value) { phase_resistance = value; parent->update_current_controller_gains(); }
        void set_current_control_bandwidth(float value) { current_control_bandwidth = value; parent->update_current_controller_gains(); }
    };

    Motor(TIM_HandleTypeDef* timer,
         uint8_t current_sensor_mask,
         float shunt_conductance,
         TGateDriver& gate_driver,
         TOpAmp& opamp,
         OnboardThermistorCurrentLimiter& fet_thermistor,
         OffboardThermistorCurrentLimiter& motor_thermistor);

    bool arm(PhaseControlLaw<3>* control_law);
    void apply_pwm_timings(uint16_t timings[3], bool tentative);
    bool disarm(bool* was_armed = nullptr);
    bool apply_config();
    bool setup();

    void update_current_controller_gains();
    void disarm_with_error(Error error);
    bool do_checks(uint32_t timestamp);
    float effective_current_lim();
    float max_available_torque();
    std::optional<float> phase_current_from_adcval(uint32_t ADCValue);
    bool measure_phase_resistance(float test_current, float max_voltage);
    bool measure_phase_inductance(float test_voltage);
    bool run_calibration();
    void update(uint32_t timestamp);

    // 下面这几个回调由 board.cpp 在合适的时机调用（中断上下文）。
    void current_meas_cb(uint32_t timestamp, std::optional<Iph_ABC_t> current);
    void dc_calib_cb(uint32_t timestamp, std::optional<Iph_ABC_t> current);
    void pwm_update_cb(uint32_t output_timestamp);

    // 硬件配置
    TIM_HandleTypeDef* const timer_;
    const uint8_t current_sensor_mask_;
    const float shunt_conductance_;
    TGateDriver& gate_driver_;
    TOpAmp& opamp_;
    OnboardThermistorCurrentLimiter& fet_thermistor_;
    OffboardThermistorCurrentLimiter& motor_thermistor_;

    Config_t config_;
    Axis* axis_ = nullptr; // 由 Axis 构造函数设置

//private:

    uint32_t n_evt_current_measurement_ = 0; // 电流采样回调计数
    uint32_t n_evt_pwm_update_ = 0;          // PWM 更新回调计数

    // 通过协议暴露给上位机的变量
    Error error_ = ERROR_NONE;
    float last_error_time_ = 0.0f; // [s] 最近一次错误的时间戳
    // 不要直接写这个变量！
    // 它仅供 safety_critical_... 系列函数使用。
    bool is_armed_ = false;
    uint8_t armed_state_ = 0; // 0=disarmed；1/2=arming（前两拍电流按 0 处理）；3=armed
    bool is_calibrated_ = false; // 在 apply_config() 里设置
    std::optional<Iph_ABC_t> current_meas_; // 已扣除零偏的相电流；无效时为 nullopt
    Iph_ABC_t DC_calib_ = {0.0f, 0.0f, 0.0f}; // [A] 三相电流传感器零偏估计
    float dc_calib_running_since_ = 0.0f; // 电流传感器零偏需要一段时间才能收敛
    float I_bus_ = 0.0f; // [A] 本电机对母线电流的贡献
    float phase_current_rev_gain_ = 0.0f; // [V/V] 放大器输出到分流电压的反向增益（由 DRV8301 设置决定）
    FieldOrientedController current_control_;
    float effective_current_lim_ = 10.0f; // [A] 叠加硬件量程与温度降额后的实际电流上限
    float max_allowed_current_ = 0.0f; // [A] 在 setup() 中设置
    float max_dc_calib_ = 0.0f; // [A] 零偏允许的最大幅值，在 setup() 中设置

    InputPort<float> torque_setpoint_src_; // 通常指向 Controller 对象的输出
    InputPort<float> phase_vel_src_; // 通常指向 Encoder 对象的输出

    float direction_ = 0.0f; // 为 -1 时，正转矩会被转换成负 Iq
    OutputPort<float2D> Vdq_setpoint_ = {{0.0f, 0.0f}}; // 送给 FOC 的 dq 轴电压给定
    OutputPort<float2D> Idq_setpoint_ = {{0.0f, 0.0f}}; // 送给 FOC 的 dq 轴电流给定
    
    PhaseControlLaw<3>* control_law_; // 当前控制律（FOC 电流环或校准用开环律）
};


#endif // __MOTOR_HPP
