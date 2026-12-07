#ifndef __THERMISTOR_HPP
#define __THERMISTOR_HPP

class Motor; // 定义在 motor.hpp

#include "current_limiter.hpp"
#include <autogen/interfaces.hpp>

class ThermistorCurrentLimiter : public CurrentLimiter, public ODriveIntf::ThermistorCurrentLimiterIntf {
public:
    virtual ~ThermistorCurrentLimiter() = default;

    // adc_channel 与多项式系数由派生类决定；温度阈值和使能直接引用派生类的 config_ 字段
    ThermistorCurrentLimiter(uint16_t adc_channel,
                             const float* const coefficients,
                             size_t num_coeffs,
                             const float& temp_limit_lower,
                             const float& temp_limit_upper,
                             const bool& enabled);

    void update();
    bool do_checks();
    float get_current_limit(float base_current_lim) const override;

    uint16_t adc_channel_;
    const float* const coefficients_;  // 电压→温度的拟合多项式系数
    const size_t num_coeffs_;
    float temperature_ = NAN; // [°C] ODrive 初始化期间为 NaN；NaN 会传播到降额计算，使 get_current_limit() 返回 0
    const float& temp_limit_lower_;  // 低于该温度不降额
    const float& temp_limit_upper_;  // 达到该温度电流降为 0
    const bool& enabled_;
    Motor* motor_ = nullptr; // 由 Motor::apply_config() 回填
    std::array<float, 2> lpf_vals_ = { 0.0f };  // 两级低通的状态
};

class OnboardThermistorCurrentLimiter : public ThermistorCurrentLimiter, public ODriveIntf::OnboardThermistorCurrentLimiterIntf {
public:
    struct Config_t {
        float temp_limit_lower = 100;  // [°C] 低于该温度不降额
        float temp_limit_upper = 120;  // [°C] 达到该温度电流降为 0
        bool enabled = true;
    };

    virtual ~OnboardThermistorCurrentLimiter() = default;
    OnboardThermistorCurrentLimiter(uint16_t adc_channel, const float* const coefficients, size_t num_coeffs);

    Config_t config_;
};

class OffboardThermistorCurrentLimiter : public ThermistorCurrentLimiter, public ODriveIntf::OffboardThermistorCurrentLimiterIntf {
public:
    static const size_t num_coeffs_ = 4;

    struct Config_t {
        float thermistor_poly_coeffs[num_coeffs_];  // 电压→温度多项式系数，最高次在前

#if HW_VERSION_MAJOR == 3
        uint16_t gpio_pin = 4;
#elif HW_VERSION_MAJOR == 4
        uint16_t gpio_pin = 2;
#endif
        float temp_limit_lower = 100;  // [°C] 低于该温度不降额
        float temp_limit_upper = 120;  // [°C] 达到该温度电流降为 0
        bool enabled = false;  // 外接热敏默认关闭，未接线时读到的电压没有意义

        // 自定义 setter：换引脚后要重新解算 ADC 通道
        OffboardThermistorCurrentLimiter* parent;
        void set_gpio_pin(uint16_t value) { gpio_pin = value; parent->decode_pin(); }
    };

    virtual ~OffboardThermistorCurrentLimiter() = default;
    OffboardThermistorCurrentLimiter();

    Config_t config_;

    bool apply_config();

private:
    // 把配置里的 GPIO 引脚映射成 ADC 通道
    void decode_pin();
};

#endif // __THERMISTOR_HPP
