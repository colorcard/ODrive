#ifndef __ENCODER_HPP
#define __ENCODER_HPP

class Encoder;

#include <board.h> // 提供 arm_math.h 所需的类型和宏
#include <Drivers/STM32/stm32_spi_arbiter.hpp>
#include "utils.hpp"
#include <autogen/interfaces.hpp>
#include "component.hpp"


// 编码器统一接口：把增量 ABZ、霍尔、SinCos、绝对 SPI 等物理接口归一化为
// 「累计计数 / 单圈圆周计数 / 电相位与电角速度」三类输出。
// 数据流：sample_now() 在 PWM 对齐的采样中断里锁存原始值（定时器 CNT、GPIO、ADC、SPI 事务），
// update() 在控制循环里解码增量、运行 PLL、计算电相位，再通过 OutputPort
// 提供给 controller 与 motor 的电流控制使用。
class Encoder : public ODriveIntf::EncoderIntf {
public:
    static constexpr uint32_t MODE_FLAG_ABS = 0x100; // 模式位标记：置位表示走绝对 SPI 通道
    static constexpr std::array<float, 6> hall_edge_defaults = 
        {0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f};

    struct Config_t {
        Mode mode = MODE_INCREMENTAL;
        float calib_range = 0.02f; // 通过 CPR 检查所允许的相对误差
        float calib_scan_distance = 16.0f * M_PI; // 电角度 rad
        float calib_scan_omega = 4.0f * M_PI; // 电角速度 rad/s
        float bandwidth = 1000.0f;
        int32_t phase_offset = 0;        // 编码器计数与转子电相位之间的偏置
        float phase_offset_float = 0.0f; // 亚计数级的相位对齐偏置
        int32_t cpr = (2048 * 4);   // CUI-AMT102 编码器的默认分辨率，
        float index_offset = 0.0f;
        bool use_index = false;
        bool pre_calibrated = false; // 为 true 表示配置里保存的 offset 已有效，
                                    // 不需要再跑 run_offset_calibration；
                                    // 此时只要找到 index 就进入 ready 状态。
        int32_t direction = 0; // 编码器计数方向相对电机的正负
        bool use_index_offset = true;
        bool enable_phase_interpolation = true; // 在计数区间内用速度插值位置
        bool find_idx_on_lockin_only = false; // 只在 lockin 扫描的恒速段响应 index
        bool ignore_illegal_hall_state = false; // 遇到 000/111 等非法状态不报错
        uint8_t hall_polarity = 0;
        bool hall_polarity_calibrated = false;
        std::array<float, 6> hall_edge_phcnt = hall_edge_defaults;
        uint16_t abs_spi_cs_gpio_pin = 1;
        uint16_t sincos_gpio_pin_sin = 3;
        uint16_t sincos_gpio_pin_cos = 4;


        // 自定义 setter：写配置的同时刷新依赖该配置的硬件或派生状态
        Encoder* parent = nullptr;
        void set_use_index(bool value) { use_index = value; parent->set_idx_subscribe(); }
        void set_find_idx_on_lockin_only(bool value) { find_idx_on_lockin_only = value; parent->set_idx_subscribe(); }
        void set_abs_spi_cs_gpio_pin(uint16_t value) { abs_spi_cs_gpio_pin = value; parent->abs_spi_cs_pin_init(); }
        void set_pre_calibrated(bool value) { pre_calibrated = value; parent->check_pre_calibrated(); }
        void set_bandwidth(float value) { bandwidth = value; parent->update_pll_gains(); }
    };

    Encoder(TIM_HandleTypeDef* timer, Stm32Gpio index_gpio,
            Stm32Gpio hallA_gpio, Stm32Gpio hallB_gpio, Stm32Gpio hallC_gpio,
            Stm32SpiArbiter* spi_arbiter);
    
    bool apply_config(ODriveIntf::MotorIntf::MotorType motor_type);
    void setup();
    void set_error(Error error);
    bool do_checks();

    void enc_index_cb();
    void set_idx_subscribe(bool override_enable = false);
    void update_pll_gains();
    void check_pre_calibrated();

    void set_linear_count(int32_t count);
    void set_circular_count(int32_t count, bool update_offset);
    bool calib_enc_offset(float voltage_magnitude);

    bool run_index_search();
    bool run_direction_find();
    bool run_hall_polarity_calibration();
    bool run_hall_phase_calibration();
    bool run_offset_calibration();
    void sample_now();
    bool read_sampled_gpio(Stm32Gpio gpio);
    void decode_hall_samples();
    int32_t hall_model(float internal_pos);
    bool update();

    TIM_HandleTypeDef* timer_;
    Stm32Gpio index_gpio_;
    Stm32Gpio hallA_gpio_;
    Stm32Gpio hallB_gpio_;
    Stm32Gpio hallC_gpio_;
    Stm32SpiArbiter* spi_arbiter_;
    Axis* axis_ = nullptr; // 由 Axis 构造函数注入

    Config_t config_;

    Error error_ = ERROR_NONE;
    bool index_found_ = false;
    bool is_ready_ = false;
    int32_t shadow_count_ = 0;  // 32 位累计计数；增量模式下由定时器 16 位差值扩展得到
    int32_t count_in_cpr_ = 0;  // 折算到 [0, cpr) 的单圈计数，用于计算电相位
    float interpolation_ = 0.0f; // [0,1) 两个编码器计数之间的插值相位
    OutputPort<float> phase_ = 0.0f;     // [rad] 电相位，已应用 direction
    OutputPort<float> phase_vel_ = 0.0f; // [rad/s] 电角速度，已应用 direction
    float pos_estimate_counts_ = 0.0f;  // [count]
    float pos_cpr_counts_ = 0.0f;  // [count]
    float delta_pos_cpr_counts_ = 0.0f;  // [count] 鉴相器结果，仅用于调试
    float vel_estimate_counts_ = 0.0f;  // [count/s]
    float pll_kp_ = 0.0f;   // [count/s / count]
    float pll_ki_ = 0.0f;   // [(count/s^2) / count]
    float calib_scan_response_ = 0.0f; // 偏置校准的调试读数
    int32_t pos_abs_ = 0;              // [count] 绝对 SPI 原始位置
    float spi_error_rate_ = 0.0f;      // [0,1] SPI 无新数据的低通错误率

    OutputPort<float> pos_estimate_ = 0.0f; // [turn] PLL 估计的多圈位置
    OutputPort<float> vel_estimate_ = 0.0f; // [turn/s] PLL 估计的速度
    OutputPort<float> pos_circular_ = 0.0f; // [turn] 按 circular_setpoint_range 取模的圆周位置

    bool pos_estimate_valid_ = false;
    bool vel_estimate_valid_ = false;

    int16_t tim_cnt_sample_ = 0; // 采样中断锁存的定时器 CNT，16 位
    static const constexpr GPIO_TypeDef* ports_to_sample[] = { GPIOA, GPIOB, GPIOC };
    uint16_t port_samples_[sizeof(ports_to_sample) / sizeof(ports_to_sample[0])]; // 采样中断锁存的 GPIO 端口值（霍尔/索引）
    // 由 low_level 的 pwm_adc_cb 更新
    uint8_t hall_state_ = 0x0; // bit[0] = HallA, .., bit[2] = HallC
    std::optional<uint8_t> last_hall_cnt_ = std::nullopt; // 用于找霍尔边沿做校准
    bool calibrate_hall_phase_ = false;
    bool sample_hall_states_ = false;
    bool sample_hall_phase_ = false;
    std::array<int, 8> states_seen_count_; // 霍尔极性校准用：8 个合法状态的计数
    std::array<int, 6> hall_phase_calib_seen_count_; // 霍尔相位校准用：6 个边沿的计数

    float sincos_sample_s_ = 0.0f; // Sin 通道采样值
    float sincos_sample_c_ = 0.0f; // Cos 通道采样值

    bool abs_spi_start_transaction();
    void abs_spi_cb(bool success);
    void abs_spi_cs_pin_init();
    bool abs_spi_pos_updated_ = false;
    Mode mode_ = MODE_INCREMENTAL;
    Stm32Gpio abs_spi_cs_gpio_;
    uint32_t abs_spi_cr1; // 绝对 SPI 的 CR1 配置缓存
    uint32_t abs_spi_cr2; // 绝对 SPI 的 CR2 配置缓存
    uint16_t abs_spi_dma_tx_[1] = {0xFFFF};
    uint16_t abs_spi_dma_rx_[1];
    Stm32SpiArbiter::SpiTask spi_task_;

    constexpr float getCoggingRatio(){
        return 1.0f / 3600.0f;
    }

};

#endif // __ENCODER_HPP
