
#include "pwm_input.hpp"
#include "odrive_main.h"

// 按 config_.pwm_mappings 里使能了 endpoint 的通道初始化输入捕获：
// 双边沿触发，配合 on_capture() 里记录的引脚电平，用“上升沿→下降沿”的时间差得到高电平宽度
void PwmInput::init() {
    TIM_IC_InitTypeDef sConfigIC;
    sConfigIC.ICPolarity = TIM_INPUTCHANNELPOLARITY_BOTHEDGE;
    sConfigIC.ICSelection = TIM_ICSELECTION_DIRECTTI;
    sConfigIC.ICPrescaler = TIM_ICPSC_DIV1;
    sConfigIC.ICFilter = 15;

    uint32_t channels[] = {TIM_CHANNEL_1, TIM_CHANNEL_2, TIM_CHANNEL_3, TIM_CHANNEL_4};

    for (size_t i = 0; i < 4; ++i) {
        if (!fibre::is_endpoint_ref_valid(odrv.config_.pwm_mappings[i].endpoint))
            continue;
        HAL_TIM_IC_ConfigChannel(htim_, &sConfigIC, channels[i]);
        HAL_TIM_IC_Start_IT(htim_, channels[i]);
    }
}

//TODO: 这些表达式按 1MHz 做了整数除法，时钟不是整数 MHz 时结果会不准
#define TIM_2_5_CLOCK_HZ        TIM_APB1_CLOCK_HZ
#define PWM_MIN_HIGH_TIME          ((TIM_2_5_CLOCK_HZ / 1000000UL) * 1000UL) // 1ms 高电平对应满量程反向
#define PWM_MAX_HIGH_TIME          ((TIM_2_5_CLOCK_HZ / 1000000UL) * 2000UL) // 2ms 高电平对应满量程正向
#define PWM_MIN_LEGAL_HIGH_TIME    ((TIM_2_5_CLOCK_HZ / 1000000UL) * 500UL) // 短于 0.5ms 的高电平视为噪声丢弃
#define PWM_MAX_LEGAL_HIGH_TIME    ((TIM_2_5_CLOCK_HZ / 1000000UL) * 2500UL) // 长于 2.5ms 的高电平视为无效帧丢弃
#define PWM_INVERT_INPUT        false

/**
 * @param channel: 通道号，范围 [0, 3]
 */
void handle_pulse(int channel, uint32_t high_time) {
    // 先丢弃明显不合法的高电平宽度（断线、噪声、帧间空闲）
    if (high_time < PWM_MIN_LEGAL_HIGH_TIME || high_time > PWM_MAX_LEGAL_HIGH_TIME)
        return;

    // 再把 1ms–2ms 的范围夹紧，按比例映射到 mapping 配置的 [min, max]
    if (high_time < PWM_MIN_HIGH_TIME)
        high_time = PWM_MIN_HIGH_TIME;
    if (high_time > PWM_MAX_HIGH_TIME)
        high_time = PWM_MAX_HIGH_TIME;
    float fraction = (float)(high_time - PWM_MIN_HIGH_TIME) / (float)(PWM_MAX_HIGH_TIME - PWM_MIN_HIGH_TIME);
    float value = odrv.config_.pwm_mappings[channel].min +
                  (fraction * (odrv.config_.pwm_mappings[channel].max - odrv.config_.pwm_mappings[channel].min));

    // 结果直接写到映射的 fibre endpoint（例如某个 controller 的 input_pos）
    fibre::set_endpoint_from_float(odrv.config_.pwm_mappings[channel].endpoint, value);
}

// 中断上下文调用：双边沿触发时，CCR 里是边沿时刻的时间戳，
// 这里用“本次下降沿 - 上次上升沿”算出高电平宽度
/**
 * @param channel: 通道号，范围 [0, 3]
 */
void PwmInput::on_capture(int channel, uint32_t timestamp) {
    static uint32_t last_timestamp[4] = { 0 };
    static bool last_pin_state[4] = { false };
    static bool last_sample_valid[4] = { false };

    if (channel >= 4)
        return;
    Stm32Gpio gpio = get_gpio(gpios_[channel]);
    if (!gpio)
        return;
    bool current_pin_state = gpio.read();

    // 只在“上一拍是高、这一拍是低”时结算一个脉冲；首拍没有参考时间戳，跳过
    if (last_sample_valid[channel]
        && (last_pin_state[channel] != PWM_INVERT_INPUT)
        && (current_pin_state == PWM_INVERT_INPUT)) {
        handle_pulse(channel, timestamp - last_timestamp[channel]);
    }

    last_timestamp[channel] = timestamp;
    last_pin_state[channel] = current_pin_state;
    last_sample_valid[channel] = true;
}

// 总入口：按捕获中断标志分发到各通道。CCRx 是捕获发生时刻的定时器计数值，
// 由硬件锁存，所以中断里读到的时刻不受软件延迟影响。
void PwmInput::on_capture() {
    if(__HAL_TIM_GET_FLAG(htim_, TIM_FLAG_CC1)) {
        __HAL_TIM_CLEAR_IT(htim_, TIM_IT_CC1);
        on_capture(0, htim_->Instance->CCR1);
    }
    if(__HAL_TIM_GET_FLAG(htim_, TIM_FLAG_CC2)) {
        __HAL_TIM_CLEAR_IT(htim_, TIM_IT_CC2);
        on_capture(1, htim_->Instance->CCR2);
    }
    if(__HAL_TIM_GET_FLAG(htim_, TIM_FLAG_CC3)) {
        __HAL_TIM_CLEAR_IT(htim_, TIM_IT_CC3);
        on_capture(2, htim_->Instance->CCR3);
    }
    if(__HAL_TIM_GET_FLAG(htim_, TIM_FLAG_CC4)) {
        __HAL_TIM_CLEAR_IT(htim_, TIM_IT_CC4);
        on_capture(3, htim_->Instance->CCR4);
    }
}
