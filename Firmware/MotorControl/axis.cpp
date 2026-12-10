
#include <stdlib.h>
#include <functional>
#include "gpio.h"

#include "odrive_main.h"
#include "utils.hpp"
#include "communication/interface_can.hpp"

Axis::Axis(int axis_num,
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
           MechanicalBrake& mechanical_brake)
    : axis_num_(axis_num),
      default_step_gpio_pin_(default_step_gpio_pin),
      default_dir_gpio_pin_(default_dir_gpio_pin),
      thread_priority_(thread_priority),
      encoder_(encoder),
      sensorless_estimator_(sensorless_estimator),
      controller_(controller),
      motor_(motor),
      trap_traj_(trap),
      min_endstop_(min_endstop),
      max_endstop_(max_endstop),
      mechanical_brake_(mechanical_brake)
{
    encoder_.axis_ = this;
    sensorless_estimator_.axis_ = this;
    controller_.axis_ = this;
    motor_.axis_ = this;
    trap_traj_.axis_ = this;
    min_endstop_.axis_ = this;
    max_endstop_.axis_ = this;
    mechanical_brake_.axis_ = this;
}

Axis::LockinConfig_t Axis::default_calibration() {
    Axis::LockinConfig_t config;
    config.current = 10.0f;           // [A]
    config.ramp_time = 0.4f;          // [s]
    config.ramp_distance = 1 * M_PI;  // [rad]
    config.accel = 20.0f;     // [rad/s^2]
    config.vel = 40.0f; // [rad/s]
    config.finish_distance = 100.0f * 2.0f * M_PI;  // [rad]
    config.finish_on_vel = false;
    config.finish_on_distance = true;
    config.finish_on_enc_idx = true;
    return config;
}

Axis::LockinConfig_t Axis::default_sensorless() {
    Axis::LockinConfig_t config;
    config.current = 10.0f;           // [A]
    config.ramp_time = 0.4f;          // [s]
    config.ramp_distance = 1 * M_PI;  // [rad]
    config.accel = 200.0f;     // [rad/s^2]
    config.vel = 400.0f; // [rad/s]
    config.finish_distance = 100.0f;  // [rad]
    config.finish_on_vel = true;
    config.finish_on_distance = false;
    config.finish_on_enc_idx = false;
    return config;
}

static void step_cb_wrapper(void* ctx) {
    reinterpret_cast<Axis*>(ctx)->step_cb();
}

bool Axis::apply_config() {
    config_.parent = this;
    decode_step_dir_pins();
    watchdog_feed();
    return true;
}

void Axis::clear_config() {
    config_ = {};
    config_.step_gpio_pin = default_step_gpio_pin_;
    config_.dir_gpio_pin = default_dir_gpio_pin_;
    config_.can.node_id = axis_num_;
}

static void run_state_machine_loop_wrapper(void* ctx) {
    reinterpret_cast<Axis*>(ctx)->run_state_machine_loop();
    reinterpret_cast<Axis*>(ctx)->thread_id_valid_ = false;
}

// @brief 在新线程中运行 run_state_machine_loop
void Axis::start_thread() {
    osThreadDef(thread_def, run_state_machine_loop_wrapper, thread_priority_, 0, stack_size_ / sizeof(StackType_t));
    thread_id_ = osThreadCreate(osThread(thread_def), this);
    thread_id_valid_ = true;
}

/**
 * @brief 阻塞，直到至少执行完一整轮控制环。
 */
bool Axis::wait_for_control_iteration() {
    // 连续等三个信号是为了排掉可能已经挂起的旧信号：
    // 返回时保证至少跑完了一整轮新的控制环，拿到的是新数据。
    osSignalWait(0x0001, osWaitForever); // 这里可能立即返回
    osSignalWait(0x0001, osWaitForever); // 这里可能等到的是“进入本函数之前”
                                         // 就已开始的那一轮控制环结束时的信号
    osSignalWait(0x0001, osWaitForever);
    return true;
}

// step/direction 接口
// 该回调运行在 GPIO 外部中断上下文：只做计数与“给定已更新”标记，不做耗时运算。
void Axis::step_cb() {
    if (step_dir_active_) {
        dir_gpio_.read() ? ++steps_ : --steps_;
        controller_.input_pos_updated();
    }
}

void Axis::decode_step_dir_pins() {
    step_gpio_ = get_gpio(config_.step_gpio_pin);
    dir_gpio_ = get_gpio(config_.dir_gpio_pin);
}

// @brief 启用/停用 step/dir 输入
void Axis::set_step_dir_active(bool active) {
    if (active) {
        // 订阅 step GPIO 的上升沿
        if (!step_gpio_.subscribe(true, false, step_cb_wrapper, this)) {
            odrv.misconfigured_ = true;
        }

        step_dir_active_ = true;
    } else {
        step_dir_active_ = false;

        // 取消 step GPIO 的订阅
        // TODO: 若在订阅期间改了 GPIO 再取消订阅，取消的会是错误的引脚。
        step_gpio_.unsubscribe();
    }
}

// @brief 做轴级检查，并调用各子组件的 do_checks
// 一切正常时返回 true。
bool Axis::do_checks(uint32_t timestamp) {
    // 子组件应通过 set_error 上报错误，错误会汇总到 axis 的 error_
    motor_.effective_current_lim();
    motor_.do_checks(timestamp);

    // 检查限位开关是否被触发；homing 过程中触发是预期行为，不算错误
    if (min_endstop_.config_.enabled && min_endstop_.rose() && !(current_state_ == AXIS_STATE_HOMING)) {
        error_ |= ERROR_MIN_ENDSTOP_PRESSED;
    } else if (max_endstop_.config_.enabled && max_endstop_.rose() && !(current_state_ == AXIS_STATE_HOMING)) {
        error_ |= ERROR_MAX_ENDSTOP_PRESSED;
    }

    return check_for_errors();
}

// @brief 喂看门狗，避免看门狗超时。
void Axis::watchdog_feed() {
    watchdog_current_value_ = get_watchdog_reset();
}

// @brief 检查看门狗是否到期，到期则置看门狗错误位。
bool Axis::watchdog_check() {
    if (!config_.enable_watchdog) return true;

    // 显式判断 > 0，避免递减时下溢回 UINT32_MAX
    if (watchdog_current_value_ > 0) {
        watchdog_current_value_--;
        return true;
    } else {
        error_ |= ERROR_WATCHDOG_TIMER_EXPIRED;
        return false;
    }
}

bool Axis::run_lockin_spin(const LockinConfig_t &lockin_config, bool remain_armed,
        std::function<bool(bool)> loop_cb) {
    CRITICAL_SECTION() {
        // 复位开环控制器的状态变量
        open_loop_controller_.Idq_setpoint_ = {0.0f, 0.0f};
        open_loop_controller_.Vdq_setpoint_ = {0.0f, 0.0f};
        open_loop_controller_.phase_ = 0.0f;
        open_loop_controller_.phase_vel_ = 0.0f;

        open_loop_controller_.max_current_ramp_ = lockin_config.current / lockin_config.ramp_time;
        open_loop_controller_.max_voltage_ramp_ = lockin_config.current / lockin_config.ramp_time;
        open_loop_controller_.max_phase_vel_ramp_ = lockin_config.accel;
        open_loop_controller_.target_current_ = motor_.config_.motor_type != Motor::MOTOR_TYPE_GIMBAL ? lockin_config.current : 0.0f;
        open_loop_controller_.target_voltage_ = motor_.config_.motor_type != Motor::MOTOR_TYPE_GIMBAL ? 0.0f : lockin_config.current;
        open_loop_controller_.target_vel_ = lockin_config.vel;
        open_loop_controller_.total_distance_ = 0.0f;

        motor_.current_control_.enable_current_control_src_ = motor_.config_.motor_type != Motor::MOTOR_TYPE_GIMBAL;
        motor_.current_control_.Idq_setpoint_src_.connect_to(&open_loop_controller_.Idq_setpoint_);
        motor_.current_control_.Vdq_setpoint_src_.connect_to(&open_loop_controller_.Vdq_setpoint_);

        motor_.current_control_.phase_src_.connect_to(&open_loop_controller_.phase_);
        acim_estimator_.rotor_phase_src_.connect_to(&open_loop_controller_.phase_);
        
        motor_.phase_vel_src_.connect_to(&open_loop_controller_.phase_vel_);
        motor_.current_control_.phase_vel_src_.connect_to(&open_loop_controller_.phase_vel_);
        acim_estimator_.rotor_phase_vel_src_.connect_to(&open_loop_controller_.phase_vel_);
    }
    wait_for_control_iteration();

    motor_.arm(&motor_.current_control_);

    bool subscribed_to_idx_once = false;
    bool success = false;
    float dir = lockin_config.vel >= 0.0f ? 1.0f : -1.0f;

    while ((requested_state_ == AXIS_STATE_UNDEFINED) && motor_.is_armed_) {
        bool reached_target_vel = std::abs(open_loop_controller_.phase_vel_.any().value_or(0.0f) - lockin_config.vel) <= std::numeric_limits<float>::epsilon();
        bool reached_target_dist = open_loop_controller_.total_distance_.any().value_or(0.0f) * dir >= lockin_config.finish_distance * dir;

        // 判断是否满足结束条件
        bool terminal_condition = (reached_target_vel && lockin_config.finish_on_vel)
                               || (reached_target_dist && lockin_config.finish_on_distance)
                               || (encoder_.index_found_ && lockin_config.finish_on_enc_idx);
        if (terminal_condition) {
            success = true;
            break;
        }

        // 达到目标转速后才启用 index 引脚：此时转向已稳定，可避免从错误方向撞上 index。
        if (reached_target_vel && !encoder_.index_found_ && !subscribed_to_idx_once) {
            encoder_.set_idx_subscribe(true);
            subscribed_to_idx_once = true;
        }

        if (loop_cb)
            if (!loop_cb(reached_target_vel))
                break;

        // TODO: 之后改用新的同步函数
        asm volatile ("" ::: "memory");
        osDelay(1);
    }

    if (!success || !remain_armed) {
        motor_.disarm();
    }

    return success;
}


bool Axis::start_closed_loop_control() {
    bool sensorless_mode = config_.enable_sensorless_mode;

    if (sensorless_mode) {
        // TODO: 如需支持重新启动，需要在此处处理
        if (!run_lockin_spin(config_.sensorless_ramp, true)) {
            return false;
        }
    }

    // 把各组件之间的数据通路接起来（OutputPort -> InputPort）
    CRITICAL_SECTION() {
        if (sensorless_mode) {
            controller_.pos_estimate_linear_src_.disconnect();
            controller_.pos_estimate_circular_src_.disconnect();
            controller_.pos_wrap_src_.disconnect();
            controller_.vel_estimate_src_.connect_to(&sensorless_estimator_.vel_estimate_);
        } else if (controller_.config_.load_encoder_axis < AXIS_COUNT) {
            Axis* ax = &axes[controller_.config_.load_encoder_axis];
            controller_.pos_estimate_circular_src_.connect_to(&ax->encoder_.pos_circular_);
            controller_.pos_wrap_src_.connect_to(&controller_.config_.circular_setpoint_range);
            controller_.pos_estimate_linear_src_.connect_to(&ax->encoder_.pos_estimate_);
            controller_.vel_estimate_src_.connect_to(&ax->encoder_.vel_estimate_);
        } else {
            controller_.pos_estimate_circular_src_.disconnect();
            controller_.pos_estimate_linear_src_.disconnect();
            controller_.pos_wrap_src_.disconnect();
            controller_.vel_estimate_src_.disconnect();
            controller_.set_error(Controller::ERROR_INVALID_LOAD_ENCODER);
            return false;
        }

        // 为避免启动瞬间的位置跳变，把给定值初始化为当前位置
        controller_.control_mode_updated();
        controller_.input_pos_updated();

        // 清掉速度环积分量，避免积分饱和（windup）导致启动冲击
        controller_.vel_integrator_torque_ = 0.0f;

        motor_.torque_setpoint_src_.connect_to(&controller_.torque_output_);
        motor_.direction_ = sensorless_mode ? 1.0f : encoder_.config_.direction;

        motor_.current_control_.enable_current_control_src_ = motor_.config_.motor_type != Motor::MOTOR_TYPE_GIMBAL;
        motor_.current_control_.Idq_setpoint_src_.connect_to(&motor_.Idq_setpoint_);
        motor_.current_control_.Vdq_setpoint_src_.connect_to(&motor_.Vdq_setpoint_);

        bool is_acim = motor_.config_.motor_type == Motor::MOTOR_TYPE_ACIM;
        // 电角度源：无感模式取估计器输出，否则用编码器
        OutputPort<float>* phase_src = sensorless_mode ? &sensorless_estimator_.phase_ : &encoder_.phase_;
        acim_estimator_.rotor_phase_src_.connect_to(phase_src);
        OutputPort<float>* stator_phase_src = is_acim ? &acim_estimator_.stator_phase_ : phase_src;
        motor_.current_control_.phase_src_.connect_to(stator_phase_src);
        // 电角速度源：无感模式用估计器，否则用编码器（ACIM 的定子量由 acim_estimator_ 再换算）
        OutputPort<float>* phase_vel_src = sensorless_mode ? &sensorless_estimator_.phase_vel_ : &encoder_.phase_vel_;
        acim_estimator_.rotor_phase_vel_src_.connect_to(phase_vel_src);
        OutputPort<float>* stator_phase_vel_src = is_acim ? &acim_estimator_.stator_phase_vel_ : phase_vel_src;
        motor_.phase_vel_src_.connect_to(stator_phase_vel_src);
        motor_.current_control_.phase_vel_src_.connect_to(stator_phase_vel_src);
        
        if (sensorless_mode) {
            // 把 lock-in 的最终转速作为闭环控制器的给定，保证模式切换时无速度跳变。
            float vel = config_.sensorless_ramp.vel / (2.0f * M_PI * motor_.config_.pole_pairs);
            controller_.input_vel_ = vel;
            controller_.vel_setpoint_ = vel;
        }
    }

    // 无感模式下电机在 lock-in 阶段已经 armed，无需再次使能。
    if (!motor_.is_armed_) {
        wait_for_control_iteration();
        motor_.arm(&motor_.current_control_);
    }

    return true;
}

bool Axis::stop_closed_loop_control() {
    motor_.disarm();
    return check_for_errors();
}

bool Axis::run_closed_loop_control_loop() {
    start_closed_loop_control();
    set_step_dir_active(config_.enable_step_dir);

    // 真正的 FOC/电流环在 8 kHz 中断（control_loop_cb）里跑；本线程只按 1ms
    // 的 tick 轮询：要么外部请求切换状态，要么电机因故障被 disarm 后退出。
    while ((requested_state_ == AXIS_STATE_UNDEFINED) && motor_.is_armed_) {
        osDelay(1);
    }

    set_step_dir_active(config_.enable_step_dir && config_.step_dir_always_on);
    stop_closed_loop_control();

    return check_for_errors();
}


// 以 homing_speed 缓慢向负方向转动，直到 min endstop 被按下。
// 按下后把线性计数设为 offset（默认 0），再走到位置 0。
bool Axis::run_homing() {
    // TODO: 这个检查理论上应放在更新循环里，否则有人可以在 homing 过程中
    // 把 endstop 关掉，导致电机一直往限位方向撞。
    if (!min_endstop_.config_.enabled) {
        return error_ |= ERROR_HOMING_WITHOUT_ENDSTOP, false;
    }

    controller_.config_.control_mode = Controller::CONTROL_MODE_VELOCITY_CONTROL;
    controller_.config_.input_mode = Controller::INPUT_MODE_VEL_RAMP;

    controller_.input_pos_ = 0.0f;
    controller_.input_pos_updated();
    controller_.input_vel_ = -controller_.config_.homing_speed;
    controller_.input_torque_ = 0.0f;

    homing_.is_homed = false;

    error_ &= ~ERROR_MIN_ENDSTOP_PRESSED;

    bool done = false;

    start_closed_loop_control();

    // 向限位方向转动，直到 min endstop 被触发
    while ((requested_state_ == AXIS_STATE_UNDEFINED) && motor_.is_armed_ && !(done = min_endstop_.get_state())) {
        osDelay(1);
    }

    stop_closed_loop_control();
    
    controller_.input_vel_ = 0.0f;

    if (!done) {
        return false;
    }

    error_ &= ~ERROR_MIN_ENDSTOP_PRESSED; // 这是有意撞限位，清掉对应错误

    std::optional<float> pos_estimate_local = encoder_.pos_estimate_.any();
    if (pos_estimate_local == std::nullopt || !pos_estimate_local.has_value()){
        return error_ |= ERROR_UNKNOWN_POSITION, false;
    }
    
    controller_.config_.control_mode = Controller::CONTROL_MODE_POSITION_CONTROL;
    controller_.config_.input_mode = Controller::INPUT_MODE_TRAP_TRAJ;

    // 先初始化闭环控制，再设置目标位置
    start_closed_loop_control();
    
    controller_.input_pos_ = pos_estimate_local.value() + min_endstop_.config_.offset;
    controller_.pos_setpoint_ = pos_estimate_local.value();
    controller_.vel_setpoint_ = 0.0f;
    controller_.input_pos_updated();

    // 同步问题：必须在进入 while 之前把 trajectory_done 置 false，
    // 这样控制器才有机会在下一次 update() 里执行 move_to_pos()。
    controller_.trajectory_done_ = false; 
    
    while ((requested_state_ == AXIS_STATE_UNDEFINED) && motor_.is_armed_ && !(done = controller_.trajectory_done_)) {
        osDelay(1);
    }

    stop_closed_loop_control();

    if (!done) {
        return false;
    }

    // 把当前位置、目标和轨迹都归零，保证后续从 0 规划到 0
    encoder_.set_linear_count(0); 
    const auto load_encoder_axis = controller_.config_.load_encoder_axis;
    if(load_encoder_axis != axis_num_ && load_encoder_axis < AXIS_COUNT) {
        axes[load_encoder_axis].encoder_.set_linear_count(0);
    }
    controller_.input_pos_ = 0.0f;
    controller_.pos_setpoint_ = 0.0f;
    controller_.vel_setpoint_ = 0.0f;
    controller_.input_pos_updated();

    // 等一拍，强制编码器估计值刷新
    osDelay(1);

    homing_.is_homed = true;

    return check_for_errors();
}

bool Axis::run_idle_loop() {
    last_drv_fault_ = motor_.gate_driver_.get_error();
    mechanical_brake_.engage();
    set_step_dir_active(config_.enable_step_dir && config_.step_dir_always_on);
    while (requested_state_ == AXIS_STATE_UNDEFINED) {
        motor_.setup();
        osDelay(1);
    }
    return check_for_errors();
}

// 无限循环：按需执行校准，然后进入相应的控制循环
// 本函数运行在 axis 线程（低优先级）：状态切换、校准流程都在这里推进，
// 而闭环的实时运算由 8 kHz 中断（ODrive::control_loop_cb）完成。
//
// 任务链展开规则：
//   STARTUP_SEQUENCE:
//     [MOTOR_CALIBRATION?] [ENCODER_INDEX_SEARCH?] [ENCODER_OFFSET_CALIBRATION?]
//     [HOMING?] [CLOSED_LOOP_CONTROL?] [IDLE]
//   FULL_CALIBRATION_SEQUENCE:
//     [MOTOR_CALIBRATION] [HALL_POLARITY?] [ENCODER_INDEX_SEARCH?]
//     [ENCODER_OFFSET_CALIBRATION] [IDLE]
//   其他单状态:
//     [requested_state] [IDLE]
// 成功：任务链左旋一格；失败：清空任务链并回 IDLE；
// 非法状态或缺前置条件：置 ERROR_INVALID_STATE，同样回 IDLE。
void Axis::run_state_machine_loop() {
    for (;;) {
        // 若有新的状态请求，就据此组装任务链（task_chain_）
        CRITICAL_SECTION() {
            if (requested_state_ != AXIS_STATE_UNDEFINED) {
                if (requested_state_ != AXIS_STATE_MOTOR_AUDIO) {
                    motor_audio_.cancel_queued();
                }
                size_t pos = 0;
                if (requested_state_ == AXIS_STATE_STARTUP_SEQUENCE) {
                    if (config_.startup_motor_calibration)
                        task_chain_[pos++] = AXIS_STATE_MOTOR_CALIBRATION;
                    if (config_.startup_encoder_index_search && encoder_.config_.use_index)
                        task_chain_[pos++] = AXIS_STATE_ENCODER_INDEX_SEARCH;
                    if (config_.startup_encoder_offset_calibration)
                        task_chain_[pos++] = AXIS_STATE_ENCODER_OFFSET_CALIBRATION;
                    if (config_.startup_homing)
                        task_chain_[pos++] = AXIS_STATE_HOMING;
                    if (config_.startup_closed_loop_control)
                        task_chain_[pos++] = AXIS_STATE_CLOSED_LOOP_CONTROL;
                    task_chain_[pos++] = AXIS_STATE_IDLE;
                } else if (requested_state_ == AXIS_STATE_FULL_CALIBRATION_SEQUENCE) {
                    task_chain_[pos++] = AXIS_STATE_MOTOR_CALIBRATION;
                    if (encoder_.config_.mode == ODriveIntf::EncoderIntf::MODE_HALL)
                        task_chain_[pos++] = AXIS_STATE_ENCODER_HALL_POLARITY_CALIBRATION;
                    if (encoder_.config_.use_index)
                        task_chain_[pos++] = AXIS_STATE_ENCODER_INDEX_SEARCH;
                    task_chain_[pos++] = AXIS_STATE_ENCODER_OFFSET_CALIBRATION;
                    task_chain_[pos++] = AXIS_STATE_IDLE;
                } else if (requested_state_ != AXIS_STATE_UNDEFINED) {
                    task_chain_[pos++] = requested_state_;
                    task_chain_[pos++] = AXIS_STATE_IDLE;
                }
                task_chain_[pos++] = AXIS_STATE_UNDEFINED;  // TODO: 这里缺少越界检查
                requested_state_ = AXIS_STATE_UNDEFINED;
                // 自动清除“非法状态”错误，允许重新请求
                error_ &= ~ERROR_INVALID_STATE;
            }
        }

        // 注意：current_state 是 task_chain_[0] 的引用

        // 执行当前状态
        // 各状态处理函数在 requested_state != AXIS_STATE_UNDEFINED 时应尽快退出
        bool status;
        switch (current_state_) {
            case AXIS_STATE_MOTOR_CALIBRATION: {
                // 下面这些错误检查是为了在出错时沿用旧行为而临时加的，
                // 等错误处理架构重做后应删除。
                // TODO: 重构后移除（https://github.com/madcowswe/ODrive/issues/526）。
                //if (odrv.any_error())
                //    goto invalid_state_label;
                status = motor_.run_calibration();
            } break;

            case AXIS_STATE_ENCODER_INDEX_SEARCH: {
                //if (odrv.any_error())
                //    goto invalid_state_label;
                if (!motor_.is_calibrated_)
                    goto invalid_state_label;

                status = encoder_.run_index_search();
            } break;

            case AXIS_STATE_ENCODER_DIR_FIND: {
                //if (odrv.any_error())
                //    goto invalid_state_label;
                if (!motor_.is_calibrated_)
                    goto invalid_state_label;

                status = encoder_.run_direction_find();
                // 让 encoder.is_ready 无需重启即可生效
                if (status)
                    encoder_.apply_config(motor_.config_.motor_type);
            } break;

            case AXIS_STATE_ENCODER_HALL_POLARITY_CALIBRATION: {
                if (!motor_.is_calibrated_)
                    goto invalid_state_label;

                status = encoder_.run_hall_polarity_calibration();
            } break;

            case AXIS_STATE_ENCODER_HALL_PHASE_CALIBRATION: {
                if (!motor_.is_calibrated_)
                    goto invalid_state_label;

                if (!encoder_.config_.hall_polarity_calibrated) {
                    encoder_.set_error(ODriveIntf::EncoderIntf::ERROR_HALL_NOT_CALIBRATED_YET);
                    goto invalid_state_label;
                }

                status = encoder_.run_hall_phase_calibration();
            } break;

            case AXIS_STATE_HOMING: {
                Controller::ControlMode stored_control_mode = controller_.config_.control_mode;
                Controller::InputMode stored_input_mode = controller_.config_.input_mode;
                
                status = run_homing();

                controller_.config_.control_mode = stored_control_mode;
                controller_.config_.input_mode = stored_input_mode;
            } break;

            case AXIS_STATE_ENCODER_OFFSET_CALIBRATION: {
                //if (odrv.any_error())
                //    goto invalid_state_label;
                if (!motor_.is_calibrated_)
                    goto invalid_state_label;
                status = encoder_.run_offset_calibration();
            } break;

            case AXIS_STATE_LOCKIN_SPIN: {
                //if (odrv.any_error())
                //    goto invalid_state_label;
                if (!motor_.is_calibrated_ || encoder_.config_.direction==0)
                    goto invalid_state_label;
                status = run_lockin_spin(config_.general_lockin, false);
            } break;

            case AXIS_STATE_CLOSED_LOOP_CONTROL: {
                //if (odrv.any_error())
                //    goto invalid_state_label;
                if (!motor_.is_calibrated_ || (encoder_.config_.direction==0 && !config_.enable_sensorless_mode))
                    goto invalid_state_label;
                watchdog_feed();
                status = run_closed_loop_control_loop();
            } break;

            case AXIS_STATE_MOTOR_AUDIO: {
                status = motor_audio_.run();
            } break;

            case AXIS_STATE_IDLE: {
                run_idle_loop();
                status = true;
            } break;

            default:
            invalid_state_label:
                error_ |= ERROR_INVALID_STATE;
                status = false;  // 失败后会被置为 idle
                break;
        }

        // 状态执行失败则回到 idle；成功则任务链前移一格，执行下一个状态
        if (!status) {
            std::fill(task_chain_.begin(), task_chain_.end(), AXIS_STATE_UNDEFINED);
            current_state_ = AXIS_STATE_IDLE;
        } else {
            std::rotate(task_chain_.begin(), task_chain_.begin() + 1, task_chain_.end());
            task_chain_.back() = AXIS_STATE_UNDEFINED;
        }
    }
}
