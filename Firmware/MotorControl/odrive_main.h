#ifndef __ODRIVE_MAIN_H
#define __ODRIVE_MAIN_H

// 硬件配置
#include <board.h>

#ifdef __cplusplus
#include <communication/interface_usb.h>
#include <communication/interface_i2c.h>
#include <communication/interface_uart.h>
#include <task_timer.hpp>
extern "C" {
#endif

// OS 相关头文件
#include <cmsis_os.h>

// extern const float elec_rad_per_enc;
extern uint32_t _reboot_cookie;

extern uint64_t serial_number;
extern char serial_number_str[13];

#ifdef __cplusplus
}

typedef struct {
    bool fully_booted;
    uint32_t uptime; // [ms]
    uint32_t min_heap_space; // FreeRTOS 堆剩余最小值 [Bytes]
    uint32_t max_stack_usage_axis; // 启动以来栈剩余空间的最小值（即峰值用量）[Bytes]
    uint32_t max_stack_usage_usb;
    uint32_t max_stack_usage_uart;
    uint32_t max_stack_usage_startup;
    uint32_t max_stack_usage_can;
    uint32_t max_stack_usage_analog;

    uint32_t stack_size_axis;
    uint32_t stack_size_usb;
    uint32_t stack_size_uart;
    uint32_t stack_size_startup;
    uint32_t stack_size_can;
    uint32_t stack_size_analog;

    int32_t prio_axis;
    int32_t prio_usb;
    int32_t prio_uart;
    int32_t prio_startup;
    int32_t prio_can;
    int32_t prio_analog;

    USBStats_t& usb = usb_stats_;
    I2CStats_t& i2c = i2c_stats_;
} SystemStats_t;

struct PWMMapping_t {
    endpoint_ref_t endpoint = {0, 0};
    float min = 0;
    float max = 0;
};

// @brief 板级通用配置，可由用户修改
struct BoardConfig_t {
    ODriveIntf::GpioMode gpio_modes[GPIO_COUNT] = {
        DEFAULT_GPIO_MODES
    };

    bool enable_uart_a = true;
    bool enable_uart_b = false;
    bool enable_uart_c = false;
    uint32_t uart_a_baudrate = 115200;
    uint32_t uart_b_baudrate = 115200;
    uint32_t uart_c_baudrate = 115200;
    bool enable_can_a = true;
    bool enable_i2c_a = false;
    ODriveIntf::StreamProtocolType uart0_protocol = ODriveIntf::STREAM_PROTOCOL_TYPE_ASCII_AND_STDOUT;
    ODriveIntf::StreamProtocolType uart1_protocol = ODriveIntf::STREAM_PROTOCOL_TYPE_ASCII_AND_STDOUT;
    ODriveIntf::StreamProtocolType uart2_protocol = ODriveIntf::STREAM_PROTOCOL_TYPE_ASCII_AND_STDOUT;
    ODriveIntf::StreamProtocolType usb_cdc_protocol = ODriveIntf::STREAM_PROTOCOL_TYPE_ASCII_AND_STDOUT;
    float max_regen_current = 0.0f;
    float brake_resistance = DEFAULT_BRAKE_RESISTANCE;
    bool enable_brake_resistor = false;
    float dc_bus_undervoltage_trip_level = DEFAULT_MIN_DC_VOLTAGE;      //<! [V] 低于此电压时电机停止运行
    float dc_bus_overvoltage_trip_level = 1.07f * HW_VERSION_VOLTAGE;   //<! [V] 高于此电压时电机停止运行。
                                                                        //<! 这是为了防止制动电阻被禁用时电源无法吸收回馈能量：
                                                                        //<! 24V 板默认 26V，48V 板默认 52V。

    /**
     * 使能后，一旦测得母线电压超过 `dc_bus_overvoltage_ramp_start`，
     * ODrive 会让制动电阻多消耗一些功率，试图把电压拉回来。
     * 
     * 制动占空比按以下方式增加：
     *  vbus_voltage == dc_bus_overvoltage_ramp_start  =>  brake_duty_cycle += 0%
     *  vbus_voltage == dc_bus_overvoltage_ramp_end  =>  brake_duty_cycle += 100%
     * 
     * 说明：
     *  - 所有电机都 disarm 时本功能仍然生效。
     *  - `brake_resistance` 非正时本功能被禁用。
     */
    bool enable_dc_bus_overvoltage_ramp = false;
    float dc_bus_overvoltage_ramp_start = 1.07f * HW_VERSION_VOLTAGE; //!< 见 `enable_dc_bus_overvoltage_ramp`。
                                                                      //!< 不要把它设得低于平时的 vbus_voltage，
                                                                      //!< 否则制动电阻会烧。
    float dc_bus_overvoltage_ramp_end = 1.07f * HW_VERSION_VOLTAGE; //!< 见 `enable_dc_bus_overvoltage_ramp`。
                                                                    //!< 必须大于 `dc_bus_overvoltage_ramp_start`，
                                                                    //!< 否则该斜坡功能被禁用。

    float dc_max_positive_current = INFINITY; // 电源能提供的最大电流 [A]
    float dc_max_negative_current = -0.01f; // 电源能吸收的最大电流（负值）[A]。通常应设为非正数；设为 -INFINITY 表示不限制。
    uint32_t error_gpio_pin = DEFAULT_ERROR_PIN;
    PWMMapping_t pwm_mappings[4];
    PWMMapping_t analog_mappings[GPIO_COUNT];
};

struct TaskTimes {
    TaskTimer sampling;
    TaskTimer control_loop_misc;
    TaskTimer control_loop_checks;
    TaskTimer dc_calib_wait;
};


// 前向声明
class Axis;
class Motor;

// TODO: 考虑搬走
// 严格来说不是线程安全的，但实际使用中问题不大
#define DEFINE_ENUM_FLAG_OPERATORS(ENUMTYPE) \
inline ENUMTYPE operator | (ENUMTYPE a, ENUMTYPE b) { return static_cast<ENUMTYPE>(static_cast<std::underlying_type_t<ENUMTYPE>>(a) | static_cast<std::underlying_type_t<ENUMTYPE>>(b)); } \
inline ENUMTYPE operator & (ENUMTYPE a, ENUMTYPE b) { return static_cast<ENUMTYPE>(static_cast<std::underlying_type_t<ENUMTYPE>>(a) & static_cast<std::underlying_type_t<ENUMTYPE>>(b)); } \
inline ENUMTYPE operator ^ (ENUMTYPE a, ENUMTYPE b) { return static_cast<ENUMTYPE>(static_cast<std::underlying_type_t<ENUMTYPE>>(a) ^ static_cast<std::underlying_type_t<ENUMTYPE>>(b)); } \
inline ENUMTYPE &operator |= (ENUMTYPE &a, ENUMTYPE b) { return reinterpret_cast<ENUMTYPE&>(reinterpret_cast<std::underlying_type_t<ENUMTYPE>&>(a) |= static_cast<std::underlying_type_t<ENUMTYPE>>(b)); } \
inline ENUMTYPE &operator &= (ENUMTYPE &a, ENUMTYPE b) { return reinterpret_cast<ENUMTYPE&>(reinterpret_cast<std::underlying_type_t<ENUMTYPE>&>(a) &= static_cast<std::underlying_type_t<ENUMTYPE>>(b)); } \
inline ENUMTYPE &operator ^= (ENUMTYPE &a, ENUMTYPE b) { return reinterpret_cast<ENUMTYPE&>(reinterpret_cast<std::underlying_type_t<ENUMTYPE>&>(a) ^= static_cast<std::underlying_type_t<ENUMTYPE>>(b)); } \
inline ENUMTYPE operator ~ (ENUMTYPE a) { return static_cast<ENUMTYPE>(~static_cast<std::underlying_type_t<ENUMTYPE>>(a)); }

#include "autogen/interfaces.hpp"

// ODrive 自身的头文件
#include <utils.hpp>
#include <low_level.h>
#include <encoder.hpp>
#include <sensorless_estimator.hpp>
#include <controller.hpp>
#include <current_limiter.hpp>
#include <thermistor.hpp>
#include <trapTraj.hpp>
#include <endstop.hpp>
#include <mechanical_brake.hpp>
#include <axis.hpp>
#include <oscilloscope.hpp>
#include <communication/communication.h>
#include <communication/can/odrive_can.hpp>

// 由 autogen/version.c 根据 git 版本信息生成
extern "C" {
extern const unsigned char fw_version_major_;
extern const unsigned char fw_version_minor_;
extern const unsigned char fw_version_revision_;
extern const unsigned char fw_version_unreleased_;
}

static Stm32Gpio get_gpio(size_t gpio_num) {
    return (gpio_num < GPIO_COUNT) ? gpios[gpio_num] : GPIO_COUNT ? gpios[0] : Stm32Gpio::none;
}

// 定义在 main.cpp 中的系统级功能
class ODrive : public ODriveIntf {
public:
    bool save_configuration() override;
    void erase_configuration() override;
    void reboot() override { NVIC_SystemReset(); }
    void enter_dfu_mode() override;
    bool any_error();
    void clear_errors() override;

    float get_adc_voltage(uint32_t gpio) override {
        return ::get_adc_voltage(get_gpio(gpio));
    }

    int32_t test_function(int32_t delta) override {
        static int cnt = 0;
        return cnt += delta;
    }

    void do_fast_checks();
    void sampling_cb();
    void control_loop_cb(uint32_t timestamp);

    Axis& get_axis(int num) { return axes[num]; }

    uint32_t get_interrupt_status(int32_t irqn);
    uint32_t get_dma_status(uint8_t stream_num);
    uint32_t get_gpio_states();
    uint64_t get_drv_fault();
    void disarm_with_error(Error error);

    Error error_ = ERROR_NONE;
    float& vbus_voltage_ = ::vbus_voltage; // TODO: 应直接引用实际变量
    float& ibus_ = ::ibus_; // TODO: 应直接引用实际变量
    float ibus_report_filter_k_ = 1.0f;

    const uint64_t& serial_number_ = ::serial_number;

    // 硬件版本在启动时会与 OTP 中的记录比对，确保运行在正确的板型上。
    const uint8_t hw_version_major_ = HW_VERSION_MAJOR;
    const uint8_t hw_version_minor_ = HW_VERSION_MINOR;
    const uint8_t hw_version_variant_ = HW_VERSION_VOLTAGE;

    // 对应的宏定义在自动生成的 version.h 中
    const uint8_t fw_version_major_ = ::fw_version_major_;
    const uint8_t fw_version_minor_ = ::fw_version_minor_;
    const uint8_t fw_version_revision_ = ::fw_version_revision_;
    const uint8_t fw_version_unreleased_ = ::fw_version_unreleased_; // 正式发布为 0，否则为 1

    bool& brake_resistor_armed_ = ::brake_resistor_armed; // TODO: 应直接引用实际变量
    bool& brake_resistor_saturated_ = ::brake_resistor_saturated; // TODO: 应直接引用实际变量
    float& brake_resistor_current_ = ::brake_resistor_current;

    SystemStats_t system_stats_;

    // 按需要修改这些值以适配自己的抓取需求
    Oscilloscope oscilloscope_{
        nullptr, // trigger_src
        0.5f, // trigger_threshold
        nullptr // data_src TODO: 需要改数据类型
    };

    ODriveCAN can_;

    BoardConfig_t config_;
    uint32_t user_config_loaded_ = 0;
    bool misconfigured_ = false;

    uint32_t test_property_ = 0;

    uint32_t last_update_timestamp_ = 0;  // 最近一次控制环的时间戳（HCLK ticks）
    uint32_t n_evt_sampling_ = 0;         // 采样中断累计次数
    uint32_t n_evt_control_loop_ = 0;     // 控制环中断累计次数
    bool task_timers_armed_ = false;      // TaskTimer 采集总开关
    TaskTimes task_times_;
    const bool otp_valid_ = ((uint8_t*)FLASH_OTP_BASE)[0] != 0xff;
};

extern ODrive odrv; // 定义在 main.cpp 中

#endif // __cplusplus

#endif /* __ODRIVE_MAIN_H */
