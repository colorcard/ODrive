#ifndef __PHASE_CONTROL_LAW_HPP
#define __PHASE_CONTROL_LAW_HPP

#include <autogen/interfaces.hpp>
#include <variant>

template<size_t N_PHASES>
class PhaseControlLaw {
public:
    /**
     * @brief 本控制律被切换为当前活动控制律时调用。
     *
     * 用来清空积分器、时间戳和缓存的测量值，保证从干净状态开始。
     */
    virtual void reset() = 0;

    /**
     * @brief 向控制律送入一组新的测量值。
     *
     * 本函数在高优先级中断上下文中调用，必须尽快返回。
     *
     * 注意：所有输入都可能是 NAN。
     *
     * @param vbus_voltage: 最近一次测得的直流母线电压。若测量不可用或无效
     *        则为 std::nullopt。
     * @param currents: 最近一次测得（或推导出）的相电流，单位 A。若没有有效
     *        测量值（例如运放未启动或传感器已饱和）则为 std::nullopt。
     * @param input_timestamp: 与 vbus_voltage 和电流测量对应的时刻
     *        （单位 HCLK ticks）。
     */
    virtual ODriveIntf::MotorIntf::Error on_measurement(
            std::optional<float> vbus_voltage,
            std::optional<std::array<float, N_PHASES>> currents,
            uint32_t input_timestamp) = 0;

    /**
     * @brief 计算指定目标时刻应使用的 PWM 时序。
     *
     * 本函数在高优先级中断上下文中调用，必须尽快返回。
     *
     * 注意：本函数可能在 on_measurement() 之前就被调用。
     * 
     * @param output_timestamp: 输出实际生效时间窗中点所对应的时刻
     *        （单位 HCLK ticks）。
     * @param pwm_timings: 该参数引用的数组用于填入期望的 PWM 时序。每个元素
     *        对应一相，取值必须落在 [0.0f, 1.0f]。
     *        出错时不要求返回有效的 PWM 时序。
     * @param ibus: 该参数指向的变量在成功时会被设为“施加上述 PWM 时序时，
     *        输出时刻附近的直流母线电流估计值”。
     *        出错时不要求返回有效的 I_bus 估计。
     * 
     * @returns: 错误码或 ERROR_NONE。若返回错误，电机会被 disarm，只有一个
     *           例外：如果本控制律自激活以来还从未返回过有效 PWM 时序，
     *           则允许它返回 ERROR_CONTROLLER_INITIALIZING 而不触发
     *           disarm。在这一阶段 PWM 还没有真正生效。
     */
    virtual ODriveIntf::MotorIntf::Error get_output(
            uint32_t output_timestamp,
            float (&pwm_timings)[N_PHASES],
            std::optional<float>* ibus) = 0;
};

// 把三相接口适配到 alpha/beta 坐标系的中间层：
//  - on_measurement() 先做 Clarke 变换，再交给子类的 alpha/beta 版本；
//  - get_output() 把子类给出的调制量送进 SVM，得到三相 PWM 时序。
class AlphaBetaFrameController : public PhaseControlLaw<3> {
private:
    ODriveIntf::MotorIntf::Error on_measurement(
            std::optional<float> vbus_voltage,
            std::optional<std::array<float, 3>> currents,
            uint32_t input_timestamp) final;

    ODriveIntf::MotorIntf::Error get_output(
            uint32_t output_timestamp,
            float (&pwm_timings)[3],
            std::optional<float>* ibus) final;

protected:
    virtual ODriveIntf::MotorIntf::Error on_measurement(
            std::optional<float> vbus_voltage,
            std::optional<float2D> Ialpha_beta,
            uint32_t input_timestamp) = 0;

    virtual ODriveIntf::MotorIntf::Error get_alpha_beta_output(
            uint32_t output_timestamp,
            std::optional<float2D>* mod_alpha_beta,
            std::optional<float>* ibus) = 0;
};

#endif // __PHASE_CONTROL_LAW_HPP