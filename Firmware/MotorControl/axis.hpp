#ifndef __AXIS_HPP
#define __AXIS_HPP

class Axis;

#include "encoder.hpp"
#include "acim_estimator.hpp"
#include "sensorless_estimator.hpp"
#include "controller.hpp"
#include "open_loop_controller.hpp"
#include "trapTraj.hpp"
#include "endstop.hpp"
#include "mechanical_brake.hpp"
#include "motor_audio.hpp"
#include "low_level.h"
#include "utils.hpp"
#include "task_timer.hpp"

#include <array>

class Axis : public ODriveIntf::AxisIntf {
public:
    struct LockinConfig_t {
        float current = 10.0f;           // [A]
        float ramp_time = 0.4f;          // [s]
        float ramp_distance = 1 * M_PI;  // [rad]
        float accel = 20.0f;     // [rad/s^2]
        float vel = 40.0f; // [rad/s]
        float finish_distance = 100.0f;  // [rad]
        bool finish_on_vel = false;
        bool finish_on_distance = false;
        bool finish_on_enc_idx = false;
    };

    struct TaskTimes {
        TaskTimer thermistor_update;
        TaskTimer encoder_update;
        TaskTimer sensorless_estimator_update;
        TaskTimer endstop_update;
        TaskTimer can_heartbeat;
        TaskTimer controller_update;
        TaskTimer open_loop_controller_update;
        TaskTimer acim_estimator_update;
        TaskTimer motor_update;
        TaskTimer current_controller_update;
        TaskTimer dc_calib;
        TaskTimer current_sense;
        TaskTimer pwm_update;
    };

    static LockinConfig_t default_calibration();
    static LockinConfig_t default_sensorless();
    static LockinConfig_t default_lockin();

    struct CANConfig_t {
        uint32_t node_id = 0;
        bool is_extended = false;
        uint32_t heartbeat_rate_ms = 100;
        uint32_t encoder_rate_ms = 10;
        uint32_t motor_error_rate_ms = 0;
        uint32_t encoder_error_rate_ms = 0;
        uint32_t controller_error_rate_ms = 0;
        uint32_t sensorless_error_rate_ms = 0;
        uint32_t encoder_count_rate_ms = 0;
        uint32_t iq_rate_ms = 0;
        uint32_t sensorless_rate_ms = 0;
        uint32_t bus_vi_rate_ms = 0;
    };

    struct Config_t {
        bool startup_motor_calibration = false;   //<! 启动时执行电机参数校准，否则跳过
        bool startup_encoder_index_search = false; //<! 启动后执行编码器 index 搜索，否则跳过
                                                // 仅当 encoder.config.use_index 也为 true 时才有效
        bool startup_encoder_offset_calibration = false; //<! 启动后执行编码器偏置校准，否则跳过
        bool startup_closed_loop_control = false; //<! 校准/启动流程结束后直接进入闭环控制
        bool startup_homing = false; //<! 校准/启动流程结束后执行 homing

        bool enable_step_dir = false; //<! 校准完成后启用 step/dir 输入
                                    //   M0 上若 enable_uart 为 true，此项无效
        bool step_dir_always_on = false; //<! 电机未使能时仍保持 step/dir 使能。
                                         //<! enable_step_dir 为 false 时本项被忽略。
                                         //<! 该设置只在状态切换到 idle 或退出闭环时生效。

        bool enable_sensorless_mode = false;

        float watchdog_timeout = 0.0f; // [s]
        bool enable_watchdog = false;

        // 默认值在 main.cpp 的配置加载流程中由 hw_config 填入
        uint16_t step_gpio_pin = 0;
        uint16_t dir_gpio_pin = 0;

        LockinConfig_t calibration_lockin = default_calibration();
        LockinConfig_t sensorless_ramp = default_sensorless();
        LockinConfig_t general_lockin;

        CANConfig_t can;

        // 自定义 setter
        Axis* parent = nullptr;
        void set_step_gpio_pin(uint16_t value) { step_gpio_pin = value; parent->decode_step_dir_pins(); }
        void set_dir_gpio_pin(uint16_t value) { dir_gpio_pin = value; parent->decode_step_dir_pins(); }
    };

    struct Homing_t {
        bool is_homed = false;
    };

    struct CAN_t {
        uint32_t last_heartbeat = 0;
        uint32_t last_encoder = 0;
        uint32_t last_motor_error = 0;
        uint32_t last_encoder_error = 0;
        uint32_t last_controller_error = 0;
        uint32_t last_sensorless_error = 0;
        uint32_t last_encoder_count = 0;
        uint32_t last_iq = 0;
        uint32_t last_sensorless = 0;
        uint32_t last_bus_vi = 0;
    };

    Axis(int axis_num,
            uint16_t default_step_gpio_pin,
            uint16_t default_dir_gpio_pin,
            osPriority thread_priority,
            Encoder& encoder,
            SensorlessEstimator& sensorless_estimator,
            Controller& controller,
            Motor& motor,
            TrapezoidalTrajectory& trap,
            Endstop& min_endstop,
            Endstop& max_endstop,
            MechanicalBrake& mechanical_brake);

    bool apply_config();
    void clear_config();

    void start_thread();
    bool wait_for_control_iteration();

    void step_cb();
    void set_step_dir_active(bool enable);
    void decode_step_dir_pins();

    bool do_checks(uint32_t timestamp);

    void watchdog_feed();
    bool watchdog_check();

    // 无错误时返回 true
    bool inline check_for_errors() {
        return error_ == ERROR_NONE;
    }

    bool start_closed_loop_control();
    bool stop_closed_loop_control();
    bool run_lockin_spin(const LockinConfig_t &lockin_config, bool remain_armed,
                std::function<bool(bool)> loop_cb = {} );
    bool run_closed_loop_control_loop();
    bool run_homing();
    bool run_idle_loop();

    constexpr uint32_t get_watchdog_reset() {
        return static_cast<uint32_t>(std::clamp<float>(config_.watchdog_timeout, 0, UINT32_MAX / (current_meas_hz + 1)) * current_meas_hz);
    }

    void run_state_machine_loop();

    // 硬件配置
    int axis_num_;
    uint16_t default_step_gpio_pin_;
    uint16_t default_dir_gpio_pin_;
    osPriority thread_priority_;
    Config_t config_;

    Encoder& encoder_;
    AcimEstimator acim_estimator_;
    SensorlessEstimator& sensorless_estimator_;
    Controller& controller_;
    OpenLoopController open_loop_controller_;
    MotorAudio motor_audio_{*this};
    Motor& motor_;
    TrapezoidalTrajectory& trap_traj_;
    Endstop& min_endstop_;
    Endstop& max_endstop_;
    MechanicalBrake& mechanical_brake_;
    TaskTimes task_times_;

    osThreadId thread_id_ = 0;
    const uint32_t stack_size_ = 2048; // Bytes
    volatile bool thread_id_valid_ = false;

    // 通过通信协议对外暴露的变量
    Error error_ = ERROR_NONE;
    bool step_dir_active_ = false; // 校准后按 config.enable_step_dir 自动启用
    int64_t steps_ = 0; // 接口层累计的 step 数
    uint32_t last_drv_fault_ = 0; // 最近一次 DRV8301 故障码

    // 构造函数中从配置初始化，协议写入时也会同步更新
    Stm32Gpio step_gpio_;
    Stm32Gpio dir_gpio_;

    // 状态机：requested_state_ 由上位机或启动流程写入；
    // 状态机线程据此展开 task_chain_，current_state_ 始终是链头（task_chain_[0]）。
    AxisState requested_state_ = AXIS_STATE_STARTUP_SEQUENCE;
    std::array<AxisState, 10> task_chain_ = { AXIS_STATE_UNDEFINED };
    AxisState& current_state_ = task_chain_.front();
    Homing_t homing_; // 回零状态（is_homed）
    CAN_t can_;       // CAN 心跳/周期报文的最近发送时刻


    // 看门狗
    uint32_t watchdog_current_value_= 0; // 看门狗倒计时计数
};


#endif /* __AXIS_HPP */
