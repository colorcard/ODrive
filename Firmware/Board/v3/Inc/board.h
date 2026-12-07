/*
 * @brief ODrive v3.x 板级配置。
 *
 * 这里放的是编译期常量：分流电阻、GPIO 数量、制动电阻默认值、
 * 控制环周期、母线分压比、电流采样范围等。
 * 与 board.cpp 的分工：board.cpp 负责“对象和中断”，本文件负责“参数”。
 */

#ifndef __BOARD_CONFIG_H
#define __BOARD_CONFIG_H

#include <stdbool.h>

// STM32 HAL 及 CubeMX 生成的外设头文件
#include <stm32f4xx_hal.h>
#include <gpio.h>
#include <spi.h>
#include <tim.h>
#include <can.h>
#include <i2c.h>
#include <usb_device.h>
#include <main.h>
#include "cmsis_os.h"

#include <arm_math.h>

#include <Drivers/STM32/stm32_system.h>

// 相电流采样电阻。v3.1-v3.3 使用 675µΩ，v3.4+ 使用 500µΩ。
// 这个值直接决定电流换算比例，刷错板型的固件会导致电流读数错误。
#if HW_VERSION_MINOR <= 3
#define SHUNT_RESISTANCE (675e-6f)
#else
#define SHUNT_RESISTANCE (500e-6f)
#endif

// ODrive v3.x 是双轴驱动器。
#define AXIS_COUNT (2)

// GPIO 总数：包含 GPIO1..GPIO8、编码器 A/B/Z、CAN_R/CAN_D 和占位 GPIO0。
// v3.4 及更早没有 GPIO6/7/8，但为了保持编号连续，仍然保留空位。
#define GPIO_COUNT  (17)

// CAN 位定时器的基准频率（2MHz）。
#define CAN_FREQ (2000000UL)

// 制动电阻默认值。v3.5+ 的 48V/56V 板默认 2Ω，其余板默认 0.47Ω。
#if HW_VERSION_MINOR >= 5 && HW_VERSION_VOLTAGE >= 48
#define DEFAULT_BRAKE_RESISTANCE (2.0f) // [Ω]
#else
#define DEFAULT_BRAKE_RESISTANCE (0.47f) // [Ω]
#endif

// 默认错误输出 GPIO（0 表示不启用）。
#define DEFAULT_ERROR_PIN 0
// 默认母线欠压保护阈值（8V），低于此值电机停止输出。
#define DEFAULT_MIN_DC_VOLTAGE 8.0f

// 上电时 GPIO1..GPIO16 的默认模式。
// 顺序与 board.cpp 里的 gpios[] 数组一致：GPIO0 占位，
// GPIO1/2 为 UART_A，GPIO3/4/5 为模拟输入，编码器和 CAN 使用固定复用。
#define DEFAULT_GPIO_MODES \
    ODriveIntf::GPIO_MODE_DIGITAL, \
    ODriveIntf::GPIO_MODE_UART_A, \
    ODriveIntf::GPIO_MODE_UART_A, \
    ODriveIntf::GPIO_MODE_ANALOG_IN, \
    ODriveIntf::GPIO_MODE_ANALOG_IN, \
    ODriveIntf::GPIO_MODE_ANALOG_IN, \
    ODriveIntf::GPIO_MODE_DIGITAL, \
    ODriveIntf::GPIO_MODE_DIGITAL, \
    ODriveIntf::GPIO_MODE_DIGITAL, \
    ODriveIntf::GPIO_MODE_ENC0, \
    ODriveIntf::GPIO_MODE_ENC0, \
    ODriveIntf::GPIO_MODE_DIGITAL_PULL_DOWN, \
    ODriveIntf::GPIO_MODE_ENC1, \
    ODriveIntf::GPIO_MODE_ENC1, \
    ODriveIntf::GPIO_MODE_DIGITAL_PULL_DOWN, \
    ODriveIntf::GPIO_MODE_CAN_A, \
    ODriveIntf::GPIO_MODE_CAN_A,

#define TIM_TIME_BASE TIM14

// 控制环周期与电流采样周期相同：每个 TIM8 更新事件触发一次采样，
// 两个更新事件（上/下计数各一次）组成一个 8kHz 控制周期。
#define CONTROL_TIMER_PERIOD_TICKS  (2 * TIM_1_8_PERIOD_CLOCKS * (TIM_1_8_RCR + 1))

// TIM1 相对 TIM8 的起始计数偏移，用来把两路 PWM 错开 90°，
// 避免两轴同时开关造成母线电流尖峰。128 tick 是实测/经验补偿量。
#define TIM1_INIT_COUNT (TIM_1_8_PERIOD_CLOCKS / 2 - 1 * 128) // TODO: 补充这个偏移的推导

// 控制时间戳与电流采样时间戳的最大允许偏差：
// M0 的采样点比控制基准早 TIM1_INIT_COUNT，M1 则对齐。
#define MAX_CONTROL_LOOP_UPDATE_TO_CURRENT_UPDATE_DELTA (TIM_1_8_PERIOD_CLOCKS / 2 + 1 * 128)

#ifdef __cplusplus
#include <Drivers/DRV8301/drv8301.hpp>
#include <Drivers/STM32/stm32_gpio.hpp>
#include <Drivers/STM32/stm32_spi_arbiter.hpp>
#include <MotorControl/pwm_input.hpp>
#include <MotorControl/thermistor.hpp>

using TGateDriver = Drv8301;
using TOpAmp = Drv8301;

#include <MotorControl/motor.hpp>
#include <MotorControl/encoder.hpp>

extern std::array<Axis, AXIS_COUNT> axes;
extern Motor motors[AXIS_COUNT];
extern OnboardThermistorCurrentLimiter fet_thermistors[AXIS_COUNT];
extern Encoder encoders[AXIS_COUNT];
extern Stm32Gpio gpios[GPIO_COUNT];

struct GpioFunction { int mode = 0; uint8_t alternate_function = 0xff; };
extern std::array<GpioFunction, 3> alternate_functions[GPIO_COUNT];

extern USBD_HandleTypeDef& usb_dev_handle;

extern Stm32SpiArbiter& ext_spi_arbiter;

extern UART_HandleTypeDef* uart_a;
extern UART_HandleTypeDef* uart_b;
extern UART_HandleTypeDef* uart_c;

extern PwmInput pwm0_input;
#endif

// 电流/控制周期，单位秒。按 168MHz、N=3500、R=2 计算为 125µs（8kHz）。
#define CURRENT_MEAS_PERIOD ( (float)2*TIM_1_8_PERIOD_CLOCKS*(TIM_1_8_RCR+1) / (float)TIM_1_8_CLOCK_HZ )
static const float current_meas_period = CURRENT_MEAS_PERIOD;

// 电流/控制频率，单位 Hz（8kHz）。
#define CURRENT_MEAS_HZ ( (float)(TIM_1_8_CLOCK_HZ) / (float)(2*TIM_1_8_PERIOD_CLOCKS*(TIM_1_8_RCR+1)) )
static const int current_meas_hz = CURRENT_MEAS_HZ;

// 母线电压分压比：24V 板为 11，48V/56V 板为 19。
#if HW_VERSION_VOLTAGE >= 48
#define VBUS_S_DIVIDER_RATIO 19.0f
#elif HW_VERSION_VOLTAGE == 24
#define VBUS_S_DIVIDER_RATIO 11.0f
#else
#error "unknown board voltage"
#endif

// DRV8301 运放输出的线性范围是 0.3V..5.7V。
// 这里把上限取到 3.0V，使其围绕 1.65V 中点对称，便于双向电流测量。
#define CURRENT_SENSE_MIN_VOLT  0.3f
#define CURRENT_SENSE_MAX_VOLT  3.0f

// v3.x 没有板级用户配置区（例如出厂校准数据），
// 因此这几个接口直接返回成功，不做额外读写。
static inline bool board_read_config() { return true; }
static inline bool board_write_config() { return true; }
static inline void board_clear_config() { }
static inline bool board_apply_config() { return true; }

void system_init();
bool board_init();
void start_timers();

#endif // __BOARD_CONFIG_H
