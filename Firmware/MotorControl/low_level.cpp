/* Includes ------------------------------------------------------------------*/

#include <board.h>

#include <cmsis_os.h>
#include <cmath>
#include <stdint.h>
#include <stdlib.h>

#include <adc.h>
#include <gpio.h>
#include <main.h>
#include <spi.h>
#include <tim.h>
#include <utils.hpp>

#include "odrive_main.h"

/* Private defines -----------------------------------------------------------*/

// #define DEBUG_PRINT

/* Private macros ------------------------------------------------------------*/
/* Private typedef -----------------------------------------------------------*/
/* Global constant data ------------------------------------------------------*/
constexpr float adc_full_scale = static_cast<float>(1UL << 12UL);
constexpr float adc_ref_voltage = 3.3f;
const uint32_t stack_size_analog_thread = 1024;  // Bytes
/* Global variables ----------------------------------------------------------*/

// 这个值由母线电压采样的 ADC 更新。
// 初始值取非零任意值，避免 ADC 读数尚未就绪时出现除零。
float vbus_voltage = 12.0f;
float ibus_ = 0.0f; // 仅用于监控上报
bool brake_resistor_armed = false;
bool brake_resistor_saturated = false;
float brake_resistor_current = 0.0f;
osThreadId analog_thread = 0;
/* Private constant data -----------------------------------------------------*/
/* CPU critical section helpers ----------------------------------------------*/

/* Safety critical functions -------------------------------------------------*/

/*
* 本节集中了所有对安全关键硬件寄存器的访问。具体包括：
*   Motor0 PWM：
*     Timer1.MOE（主输出使能）
*     Timer1.CCR1（比较寄存器 1）
*     Timer1.CCR2（比较寄存器 2）
*     Timer1.CCR3（比较寄存器 3）
*   Motor1 PWM：
*     Timer8.MOE（主输出使能）
*     Timer8.CCR1（比较寄存器 1）
*     Timer8.CCR2（比较寄存器 2）
*     Timer8.CCR3（比较寄存器 3）
*   制动电阻 PWM：
*     Timer2.CCR3（比较寄存器 3）
*     Timer2.CCR4（比较寄存器 4）
* 
* 这里依赖以下前提：
*   - 硬件行为与数据手册一致：
*     http://www.st.com/content/ccc/resource/technical/document/reference_manual/3d/6d/5a/66/b4/99/40/d4/DM00031020.pdf/files/DM00031020.pdf/jcr:content/translations/en.DM00031020.pdf
*     该前提也意味着不存在辐射等原因引起的硬件错误。
*   - 启动完成后，本节用到的所有变量只由本节代码修改（函数参数除外）。
*     该前提也意味着不存在内存损坏。
*   - 代码由符合 C 标准的编译器编译。
*
* 另外：
*   - 在调用 safety_critical_arm_motor_pwm 与
*     safety_critical_disarm_motor_pwm 之间，电机的 Ibus 电流应保持为正确值，
*     并且 update_brake_resistor 会被高频调用。
*/


// @brief 使能制动电阻 PWM。
//
// 先把所有电机的 I_bus_ 清零，作为母线电流累计的起点，再置位使能标志；
// 两路比较值先设为默认的不制动状态，等待 update_brake_current() 写入实际占空比。
void safety_critical_arm_brake_resistor() {
    CRITICAL_SECTION() {
        for (size_t i = 0; i < AXIS_COUNT; ++i) {
            axes[i].motor_.I_bus_ = 0.0f;
        }
        brake_resistor_armed = true;
#if HW_VERSION_MAJOR == 3
        htim2.Instance->CCR3 = 0;
        htim2.Instance->CCR4 = TIM_APB1_PERIOD_CLOCKS + 1;
#endif
    }
}

// @brief 关闭制动电阻，并因此连带关闭所有电机的 PWM 输出。
// 调用之后，只能通过 safety_critical_arm_brake_resistor() 重新使能制动电阻。
void safety_critical_disarm_brake_resistor() {
    bool brake_resistor_was_armed = brake_resistor_armed;

    CRITICAL_SECTION() {
        brake_resistor_armed = false;
#if HW_VERSION_MAJOR == 3
        htim2.Instance->CCR3 = 0;
        htim2.Instance->CCR4 = TIM_APB1_PERIOD_CLOCKS + 1;
#endif
    }

    // 必须判断 brake_resistor_was_armed，否则 disarm() 与本函数会无限递归
    if (brake_resistor_was_armed) {
        for (auto& axis: axes) {
            axis.motor_.disarm();
        }
    }
}

// @brief 更新制动电阻 PWM 时序，除非制动电阻处于 disarm 状态。
//
// low_off/high_on 是中心对齐计数下的比较值；两者之差即死区，必须不小于
// TIM_APB1_DEADTIME_CLOCKS，否则会直通（上下管同时导通）。
void safety_critical_apply_brake_resistor_timings(uint32_t low_off, uint32_t high_on) {
    if (high_on - low_off < TIM_APB1_DEADTIME_CLOCKS) {
        odrv.disarm_with_error(ODrive::ERROR_BRAKE_DEADTIME_VIOLATION);
    }

    CRITICAL_SECTION() {
        if (brake_resistor_armed) {
#if HW_VERSION_MAJOR == 3
            // 安全地更新上下管时序：为避免竞态，先把两个比较值复位到安全状态，
            // 再写入新值。ch3 为低边，ch4 为高边。
            htim2.Instance->CCR3 = 0;
            htim2.Instance->CCR4 = TIM_APB1_PERIOD_CLOCKS + 1;
            htim2.Instance->CCR3 = low_off;
            htim2.Instance->CCR4 = high_on;
#endif
        }
    }
}

/* Function implementations --------------------------------------------------*/

void start_adc_pwm() {
    // 先 disarm 所有电机
    for (auto& axis: axes) {
        axis.motor_.disarm();
    }

    for (Motor& motor: motors) {
        // 初始化 PWM：三相比较值先设为 50% 占空比
        int half_load = TIM_1_8_PERIOD_CLOCKS / 2;
        motor.timer_->Instance->CCR1 = half_load;
        motor.timer_->Instance->CCR2 = half_load;
        motor.timer_->Instance->CCR3 = half_load;

        // 使能 PWM 输出通道（此时仍被 MOE 屏蔽，功率级不会动作）
        motor.timer_->Instance->CCER |= (TIM_CCx_ENABLE << TIM_CHANNEL_1);
        motor.timer_->Instance->CCER |= (TIM_CCxN_ENABLE << TIM_CHANNEL_1);
        motor.timer_->Instance->CCER |= (TIM_CCx_ENABLE << TIM_CHANNEL_2);
        motor.timer_->Instance->CCER |= (TIM_CCxN_ENABLE << TIM_CHANNEL_2);
        motor.timer_->Instance->CCER |= (TIM_CCx_ENABLE << TIM_CHANNEL_3);
        motor.timer_->Instance->CCER |= (TIM_CCxN_ENABLE << TIM_CHANNEL_3);
    }

    // 使能 ADC 及其中断
    __HAL_ADC_ENABLE(&hadc1);
    __HAL_ADC_ENABLE(&hadc2);
    __HAL_ADC_ENABLE(&hadc3);
    // 等待 2ms 让 ADC 稳定（原注释 "Warp field stabilize" 是玩笑说法）
    osDelay(2);


    start_timers();


    // 制动电阻 PWM 以不制动的默认状态启动
#if HW_VERSION_MAJOR == 3
    htim2.Instance->CCR3 = 0;
    htim2.Instance->CCR4 = TIM_APB1_PERIOD_CLOCKS + 1;
    HAL_TIM_PWM_Start(&htim2, TIM_CHANNEL_3);
    HAL_TIM_PWM_Start(&htim2, TIM_CHANNEL_4);
#endif

    if (odrv.config_.enable_brake_resistor) {
        safety_critical_arm_brake_resistor();
    }
}

// @brief ADC1 的测量结果由 DMA 写入这个缓冲区
uint16_t adc_measurements_[ADC_CHANNEL_COUNT] = { 0 };

// @brief 启动 ADC1 上的通用 ADC。
// 测得的电压可用 get_adc_voltage() 读取。
//
// ADC1 被配置为按 0~15 通道轮询连续采样，DMA 负责把 12 bit 结果搬到
// adc_measurements_，整个过程不占用 CPU。
//
// ADC1 的注入组（高优先级）通道用于采样 vbus_voltage，由 TIM1 以电机控制环
// 的频率触发，因此母线电压和相电流在同一控制节拍上更新。
void start_general_purpose_adc() {
    ADC_ChannelConfTypeDef sConfig;

    // Configure the global features of the ADC (Clock, Resolution, Data Alignment and number of conversion)
    hadc1.Instance = ADC1;
    hadc1.Init.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV4;
    hadc1.Init.Resolution = ADC_RESOLUTION_12B;
    hadc1.Init.ScanConvMode = ENABLE;
    hadc1.Init.ContinuousConvMode = ENABLE;
    hadc1.Init.DiscontinuousConvMode = DISABLE;
    hadc1.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_NONE;
    hadc1.Init.ExternalTrigConv = ADC_SOFTWARE_START;
    hadc1.Init.DataAlign = ADC_DATAALIGN_RIGHT;
    hadc1.Init.NbrOfConversion = ADC_CHANNEL_COUNT;
    hadc1.Init.DMAContinuousRequests = ENABLE;
    hadc1.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
    if (HAL_ADC_Init(&hadc1) != HAL_OK) {
        odrv.misconfigured_ = true; // TODO: 借用这个标志来表示初始化失败，语义上不太合适
        return;
    }

    // 设置采样序列（通道 0 ... 通道 15）
    sConfig.SamplingTime = ADC_SAMPLETIME_15CYCLES;
    for (uint32_t channel = 0; channel < ADC_CHANNEL_COUNT; ++channel) {
        sConfig.Channel = channel << ADC_CR1_AWDCH_Pos;
        sConfig.Rank = channel + 1; // rank 从 1 开始编号
        if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK) {
            odrv.misconfigured_ = true; // TODO: 借用这个标志来表示初始化失败，语义上不太合适
            return;
        }
    }

    HAL_ADC_Start_DMA(&hadc1, reinterpret_cast<uint32_t*>(adc_measurements_), ADC_CHANNEL_COUNT);
}

// @brief 返回指定引脚对应的 ADC 电压。
// 仅当该 GPIO 自启动以来没有被其它功能占用时才有效，否则必须先切成模拟模式。
// 若引脚没有对应的 ADC1 通道则返回 -1.0f。
//
// 在 ODrive 3.3 和 3.4 上可用本函数的引脚为：
//  GPIO_1、GPIO_2、GPIO_3、GPIO_4，以及部分连接板载传感器的引脚
//  （M0_TEMP、M1_TEMP、AUX_TEMP）
//
// ADC 在后台以约 30kHz 采样，不占用 CPU。
//
// 细节：16 次转换每次需要 (15+26) 个 ADC 时钟周期，因此整个序列的更新率为：
//  21000kHz / (15+26) / 16 = 32kHz
// 注入组的 vbus 测量会打断/插入序列，所以实际频率略低。
float get_adc_voltage(Stm32Gpio gpio) {
    return get_adc_relative_voltage(gpio) * adc_ref_voltage;
}

float get_adc_relative_voltage(Stm32Gpio gpio) {
    const uint16_t channel = channel_from_gpio(gpio);
    return get_adc_relative_voltage_ch(channel);
}

// @brief 给定 GPIO 端口和引脚，返回对应的 adc_channel。
// 若没有对应通道则返回 UINT16_MAX。
uint16_t channel_from_gpio(Stm32Gpio gpio) {
    uint32_t channel = UINT32_MAX;
    if (gpio.port_ == GPIOA) {
        if (gpio.pin_mask_ == GPIO_PIN_0)
            channel = 0;
        else if (gpio.pin_mask_ == GPIO_PIN_1)
            channel = 1;
        else if (gpio.pin_mask_ == GPIO_PIN_2)
            channel = 2;
        else if (gpio.pin_mask_ == GPIO_PIN_3)
            channel = 3;
        else if (gpio.pin_mask_ == GPIO_PIN_4)
            channel = 4;
        else if (gpio.pin_mask_ == GPIO_PIN_5)
            channel = 5;
        else if (gpio.pin_mask_ == GPIO_PIN_6)
            channel = 6;
        else if (gpio.pin_mask_ == GPIO_PIN_7)
            channel = 7;
    } else if (gpio.port_ == GPIOB) {
        if (gpio.pin_mask_ == GPIO_PIN_0)
            channel = 8;
        else if (gpio.pin_mask_ == GPIO_PIN_1)
            channel = 9;
    } else if (gpio.port_ == GPIOC) {
        if (gpio.pin_mask_ == GPIO_PIN_0)
            channel = 10;
        else if (gpio.pin_mask_ == GPIO_PIN_1)
            channel = 11;
        else if (gpio.pin_mask_ == GPIO_PIN_2)
            channel = 12;
        else if (gpio.pin_mask_ == GPIO_PIN_3)
            channel = 13;
        else if (gpio.pin_mask_ == GPIO_PIN_4)
            channel = 14;
        else if (gpio.pin_mask_ == GPIO_PIN_5)
            channel = 15;
    }
    return channel;
}

// @brief 给定 adc 通道号，返回相对于 adc_ref_voltage 的电压比值
// 通道无效时返回 -1.0f。
float get_adc_relative_voltage_ch(uint16_t channel) {
    if (channel < ADC_CHANNEL_COUNT)
        return (float)adc_measurements_[channel] / adc_full_scale;
    else
        return -1.0f;
}

//--------------------------------
// 中断回调
//--------------------------------

void vbus_sense_adc_cb(uint32_t adc_value) {
    // 分压比在板级参数中给出，这里把 ADC 码值直接换算成母线电压 [V]
    constexpr float voltage_scale = adc_ref_voltage * VBUS_S_DIVIDER_RATIO / adc_full_scale;
    vbus_voltage = adc_value * voltage_scale;
}

// @brief 汇总各电机的母线电流贡献，并据此更新制动电阻 PWM。
//
// 数据流：各轴 I_bus_ 求和（放电为正）-> 超过 max_regen_current 的部分由
// 制动电阻吸收 -> 换算成占空比写进 TIM2 比较寄存器。过压斜坡项则在母线
// 电压接近上限时主动增加制动，防止回馈能量把母线顶高。
void update_brake_current() {
    float Ibus_sum = 0.0f;
    for (size_t i = 0; i < AXIS_COUNT; ++i) {
        if (axes[i].motor_.is_armed_) {
            Ibus_sum += axes[i].motor_.I_bus_;
        }
    }

    float brake_duty = 0.0f;
    float brake_current = 0.0f;
    if (odrv.config_.enable_brake_resistor) {
        if (!(odrv.config_.brake_resistance > 0.0f)) {
            odrv.disarm_with_error(ODrive::ERROR_INVALID_BRAKE_RESISTANCE);
            return;
        }
    
        // 回馈电流超过允许值（即 -Ibus > max_regen_current）后才开始制动
        brake_current = -Ibus_sum - odrv.config_.max_regen_current;
        brake_duty = brake_current * odrv.config_.brake_resistance / vbus_voltage;
        
        // 母线过压斜坡：电压越过 ramp_start 后线性增加制动占空比，
        // 到 ramp_end 时达到满额，让能量提前泄放到制动电阻而不是继续抬升母线
        if (odrv.config_.enable_dc_bus_overvoltage_ramp && (odrv.config_.brake_resistance > 0.0f) && (odrv.config_.dc_bus_overvoltage_ramp_start < odrv.config_.dc_bus_overvoltage_ramp_end)) {
            brake_duty += std::max((vbus_voltage - odrv.config_.dc_bus_overvoltage_ramp_start) / (odrv.config_.dc_bus_overvoltage_ramp_end - odrv.config_.dc_bus_overvoltage_ramp_start), 0.0f);
        }

        if (is_nan(brake_duty)) {
            // 关闭所有电机和制动电阻，并给所有电机置错误码。
            odrv.disarm_with_error(ODrive::ERROR_BRAKE_DUTY_CYCLE_NAN);
            return;
        }

        if (brake_duty >= 0.95f) {
            brake_resistor_saturated = true;
        }

        // 占空比上限取 95%，留出时间给自举电容充电
        brake_duty = std::clamp(brake_duty, 0.0f, 0.95f);

        // 因为前面已经检查过 brake_resistance != 0，这里不会算出 NaN
        //（即使有竞态也是安全的）。
        brake_current = brake_duty * vbus_voltage / odrv.config_.brake_resistance;
        Ibus_sum += brake_duty * vbus_voltage / odrv.config_.brake_resistance;
    } else {
        brake_duty = 0;
    }

    brake_resistor_current = brake_current;
    ibus_ += odrv.ibus_report_filter_k_ * (Ibus_sum - ibus_);

    if (Ibus_sum > odrv.config_.dc_max_positive_current) {
        odrv.disarm_with_error(ODrive::ERROR_DC_BUS_OVER_CURRENT);
        return;
    }
    if (Ibus_sum < odrv.config_.dc_max_negative_current) {
        odrv.disarm_with_error(ODrive::ERROR_DC_BUS_OVER_REGEN_CURRENT);
        return;
    }
    
    int high_on = (int)(TIM_APB1_PERIOD_CLOCKS * (1.0f - brake_duty));
    int low_off = high_on - TIM_APB1_DEADTIME_CLOCKS;
    if (low_off < 0) low_off = 0;
    safety_critical_apply_brake_resistor_timings(low_off, high_on);
}


/* 模拟量速度控制输入 */

static void update_analog_endpoint(const struct PWMMapping_t *map, int gpio)
{
    // 先把 0..3.3V 归一化到 0..1，再按 min/max 线性映射成目标量（如速度给定）
    float fraction = get_adc_voltage(get_gpio(gpio)) / 3.3f;
    float value = map->min + (fraction * (map->max - map->min));
    fibre::set_endpoint_from_float(map->endpoint, value);
}

static void analog_polling_thread(void *)
{
    while (true) {
        for (int i = 0; i < GPIO_COUNT; i++) {
            struct PWMMapping_t *map = &odrv.config_.analog_mappings[i];

            // 只更新已经绑定到有效端点的映射
            if (fibre::is_endpoint_ref_valid(map->endpoint))
                update_analog_endpoint(map, i);
        }
        osDelay(10); // 10ms 轮询一次，对模拟输入来说足够快
    }
}

void start_analog_thread() {
    osThreadDef(analog_thread_def, analog_polling_thread, osPriorityLow, 0, stack_size_analog_thread / sizeof(StackType_t));
    analog_thread = osThreadCreate(osThread(analog_thread_def), NULL);
}
