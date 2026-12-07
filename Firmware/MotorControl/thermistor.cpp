#include "odrive_main.h"

#include "low_level.h"

ThermistorCurrentLimiter::ThermistorCurrentLimiter(uint16_t adc_channel,
                                                   const float* const coefficients,
                                                   size_t num_coeffs,
                                                   const float& temp_limit_lower,
                                                   const float& temp_limit_upper,
                                                   const bool& enabled) :
    adc_channel_(adc_channel),
    coefficients_(coefficients),
    num_coeffs_(num_coeffs),
    temperature_(NAN),
    temp_limit_lower_(temp_limit_lower),
    temp_limit_upper_(temp_limit_upper),
    enabled_(enabled)
{
}

// 由控制循环按 current_meas_period 调用：采样 ADC → 多项式换算温度 → 多级低通
void ThermistorCurrentLimiter::update() {
    const float normalized_voltage = get_adc_relative_voltage_ch(adc_channel_);
    float raw_temperature_ = horner_poly_eval(normalized_voltage, coefficients_, num_coeffs_);

    constexpr float tau = 0.1f; // [sec] 温度低通的时间常数，滤掉 ADC 噪声
    float k = current_meas_period / tau;
    float val = raw_temperature_;
    // 级联多级一阶低通：输出更平滑，代价是相位滞后（温度变化慢，可以接受）
    for (float& lpf_val : lpf_vals_) {
        lpf_val += k * (val - lpf_val);
        val = lpf_val;
    }
    // 多项式在非物理输入（如 ADC 悬浮）下可能算出 NaN，此时把滤波状态清零避免 NaN 一直传播
    if (is_nan(val)) {
        lpf_vals_.fill(0.0f);
    }
    temperature_ = lpf_vals_.back();
}

// 硬性温度检查：超过上限 5°C 返回 false，由 Motor::do_checks() 触发过温错误并停机；
// 留 5°C 余量避免在阈值附近反复跳变
bool ThermistorCurrentLimiter::do_checks() {
    if (enabled_ && temperature_ >= temp_limit_upper_ + 5) {
        return false;
    }
    return true;
}

// 在 [temp_limit_lower, temp_limit_upper] 之间做线性降额：
// 到下限时保持满电流，到上限时电流降到 0，中间按比例插值
float ThermistorCurrentLimiter::get_current_limit(float base_current_lim) const {
    if (!enabled_) {
        return base_current_lim;
    }

    const float temp_margin = temp_limit_upper_ - temperature_;
    const float derating_range = temp_limit_upper_ - temp_limit_lower_;
    float thermal_current_lim = base_current_lim * (temp_margin / derating_range);
    // 已超过上限或算不出有效值时按 0 处理，随后由 do_checks() 决定是否报错停机
    if (thermal_current_lim < 0.0f || is_nan(thermal_current_lim)) {
        thermal_current_lim = 0.0f;
    }

    // 降额只会更严格，不会放宽原本的电流限制
    return std::min(thermal_current_lim, base_current_lim);
}

// 板载热敏电阻：系数和 ADC 通道来自 board 定义，温度阈值来自本对象自己的 config_
OnboardThermistorCurrentLimiter::OnboardThermistorCurrentLimiter(uint16_t adc_channel, const float* const coefficients, size_t num_coeffs) :
    ThermistorCurrentLimiter(adc_channel,
                             coefficients,
                             num_coeffs,
                             config_.temp_limit_lower,
                             config_.temp_limit_upper,
                             config_.enabled)
{
}

// 外接热敏电阻：占位时 ADC 通道先填 UINT16_MAX，构造后立刻按 GPIO 引脚解算出真实通道
OffboardThermistorCurrentLimiter::OffboardThermistorCurrentLimiter() :
    ThermistorCurrentLimiter(UINT16_MAX,
                             &config_.thermistor_poly_coeffs[0],
                             num_coeffs_,
                             config_.temp_limit_lower,
                             config_.temp_limit_upper,
                             config_.enabled)
{
    decode_pin();
}

// 配置变更后重新应用：更新 parent 指针并重新解算 GPIO→ADC 通道的映射
bool OffboardThermistorCurrentLimiter::apply_config() {
    config_.parent = this;
    decode_pin();
    return true;
}

// GPIO 号到 ADC 通道的映射由板级定义决定，换引脚后必须重新解算
void OffboardThermistorCurrentLimiter::decode_pin() {
    adc_channel_ = channel_from_gpio(get_gpio(config_.gpio_pin));
}
