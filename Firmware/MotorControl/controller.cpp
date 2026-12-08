
#include "odrive_main.h"
#include <algorithm>
#include <numeric>

bool Controller::apply_config() {
    config_.parent = this;
    update_filter_gains();
    return true;
}

void Controller::reset() {
    // pos_setpoint 由闭环启动/切换控制模式的流程用当前估计位置赋值（见 control_mode_updated），
    // 这里清零反而会制造一个从 0 开始的假位置误差
    vel_setpoint_ = 0.0f;
    vel_integrator_torque_ = 0.0f;
    torque_setpoint_ = 0.0f;
    mechanical_power_ = 0.0f;
    electrical_power_ = 0.0f;
}

void Controller::set_error(Error error) {
    error_ |= error;
    // 记录出错的时刻（以控制周期计数换算），方便上位机判断错误是否还在持续发生
    last_error_time_ = odrv.n_evt_control_loop_ * current_meas_period;
}

//--------------------------------
// 指令处理：把上位机输入的 input_pos/input_vel/input_torque
// 换算成轨迹起点或增量目标
//--------------------------------


// 以当前 setpoint（而不是实测位置）为起点重新规划轨迹，
// 这样连续下发新目标时不会因为跟踪滞后而反复“跳回”实测位置
void Controller::move_to_pos(float goal_point) {
    axis_->trap_traj_.planTrapezoidal(goal_point, pos_setpoint_, vel_setpoint_,
                                 axis_->trap_traj_.config_.vel_limit,
                                 axis_->trap_traj_.config_.accel_limit,
                                 axis_->trap_traj_.config_.decel_limit);
    axis_->trap_traj_.t_ = 0.0f;
    trajectory_done_ = false;
}

void Controller::move_incremental(float displacement, bool from_input_pos = true){
    if(from_input_pos){
        input_pos_ += displacement;
    } else{
        input_pos_ = pos_setpoint_ + displacement;
    }

    input_pos_updated();
}

void Controller::start_anticogging_calibration() {
    // 齿槽表 cogging_map 是定长数组，编译期已确定；这里只要求轴当前无错误，
    // 避免带着故障（如编码器未就绪）去跑标定，得到一张错误的表
    if (axis_->error_ == Axis::ERROR_NONE) {
        config_.anticogging.calib_anticogging = true;
    }
}

float Controller::remove_anticogging_bias()
{
    auto& cogmap = config_.anticogging.cogging_map;
    
    auto sum = std::accumulate(std::begin(cogmap), std::end(cogmap), 0.0f);
    auto average = sum / std::size(cogmap);

    for(auto& val : cogmap) {
        val -= average;
    }

    return average;
}


/*
 * 齿槽转矩补偿（anti-cogging）的标定流程：
 * 依次走到每个编码器位置点，等位置误差和速度都进入阈值（认为已经稳住），
 * 再采样维持该位置所需的电流（这里取速度积分器的输出）。
 *
 * 这份“保持转矩”随后作为前馈项叠加到控制环上，抵消齿槽引起的转矩波动。
 */
bool Controller::anticogging_calibration(float pos_estimate, float vel_estimate) {
    float pos_err = input_pos_ - pos_estimate;
    if (std::abs(pos_err) <= config_.anticogging.calib_pos_threshold / (float)axis_->encoder_.config_.cpr &&
        std::abs(vel_estimate) < config_.anticogging.calib_vel_threshold / (float)axis_->encoder_.config_.cpr) {
        config_.anticogging.cogging_map[std::clamp<uint32_t>(config_.anticogging.index++, 0, 3600)] = vel_integrator_torque_;
    }
    if (config_.anticogging.index < 3600) {
        config_.control_mode = CONTROL_MODE_POSITION_CONTROL;
        input_pos_ = config_.anticogging.index * axis_->encoder_.getCoggingRatio();
        input_vel_ = 0.0f;
        input_torque_ = 0.0f;
        input_pos_updated();
        return false;
    } else {
        config_.anticogging.index = 0;
        config_.control_mode = CONTROL_MODE_POSITION_CONTROL;
        input_pos_ = 0.0f;  // 标定结束后回到 0 位置
        input_vel_ = 0.0f;
        input_torque_ = 0.0f;
        input_pos_updated();
        anticogging_valid_ = true;
        config_.anticogging.calib_anticogging = false;
        return true;
    }
}

void Controller::set_input_pos_and_steps(float const pos) {
    input_pos_ = pos;
    if (config_.circular_setpoints) {
        float const range = config_.circular_setpoint_range;
        axis_->steps_ = (int64_t)(fmodf_pos(pos, range) / range * config_.steps_per_circular_range);
    } else {
        axis_->steps_ = (int64_t)(pos * config_.steps_per_circular_range);
    }
}

bool Controller::control_mode_updated() {
    if (config_.control_mode >= CONTROL_MODE_POSITION_CONTROL) {
        std::optional<float> estimate = (config_.circular_setpoints ?
                                pos_estimate_circular_src_ :
                                pos_estimate_linear_src_).any();
        if (!estimate.has_value()) {
            return false;
        }

        pos_setpoint_ = *estimate;
        set_input_pos_and_steps(*estimate);
    }
    return true;
}


void Controller::update_filter_gains() {
    float bandwidth = std::min(config_.input_filter_bandwidth, 0.25f * current_meas_hz);
    input_filter_ki_ = 2.0f * bandwidth;  // 连续域带宽到离散域增益的基本换算
    input_filter_kp_ = 0.25f * (input_filter_ki_ * input_filter_ki_); // 取临界阻尼，阶跃输入不过冲
}

static float limitVel(const float vel_limit, const float vel_estimate, const float vel_gain, const float torque) {
    // 把“速度上限”折算成转矩上下限：离上限越远允许的转矩越大，越过上限后变成反向制动
    float Tmax = (vel_limit - vel_estimate) * vel_gain;
    float Tmin = (-vel_limit - vel_estimate) * vel_gain;
    return std::clamp(torque, Tmin, Tmax);
}

/*
控制律总览（每个 8 kHz 周期执行一次）：
  input_mode  决定给定怎么生成；
  control_mode 决定启用哪几层反馈。
  位置环：vel_des = vel_ff + pos_gain * (pos_setpoint - pos_estimate)
  速度环：torque  = torque_ff + vel_gain * (vel_des - vel_estimate) + vel_integrator_torque
  积分器：vel_integrator_torque += vel_integrator_gain * T_s * (vel_des - vel_estimate)
  限幅顺序：vel_limit -> Tlim -> 积分抗饱和；输出 torque_output_。
  单位：位置 turn，速度 turn/s，转矩 N·m；增益单位见 Config_t 的注释。
*/
// 由电流环按固定周期 current_meas_period 调用：读入编码器估计值，按 input_mode
// 生成 setpoint，再依次经过位置环、速度环、限幅，最后输出转矩给定 torque_output_。
bool Controller::update() {
    std::optional<float> pos_estimate_linear = pos_estimate_linear_src_.present();
    std::optional<float> pos_estimate_circular = pos_estimate_circular_src_.present();
    std::optional<float> pos_wrap = pos_wrap_src_.present();
    std::optional<float> vel_estimate = vel_estimate_src_.present();

    std::optional<float> anticogging_pos_estimate = axis_->encoder_.pos_estimate_.present();
    std::optional<float> anticogging_vel_estimate = axis_->encoder_.vel_estimate_.present();

    if (axis_->step_dir_active_) {
        if (config_.circular_setpoints) {
            if (!pos_wrap.has_value()) {
                set_error(ERROR_INVALID_CIRCULAR_RANGE);
                return false;
            }
            input_pos_ = (float)(axis_->steps_ % config_.steps_per_circular_range) * (*pos_wrap / (float)(config_.steps_per_circular_range));
        } else {
            input_pos_ = (float)(axis_->steps_) / (float)(config_.steps_per_circular_range);
        }
    }

    if (config_.anticogging.calib_anticogging) {
        if (!anticogging_pos_estimate.has_value() || !anticogging_vel_estimate.has_value()) {
            set_error(ERROR_INVALID_ESTIMATE);
            return false;
        }
        // non-blocking：每个控制周期只推进一步，标定期间控制环照常运行
        anticogging_calibration(*anticogging_pos_estimate, *anticogging_vel_estimate);
    }

    // TODO 目前只对位置做了循环卷绕，2 阶滤波器等环节的循环增量还没处理
    if (config_.circular_setpoints) {
        if (!pos_wrap.has_value()) {
            set_error(ERROR_INVALID_CIRCULAR_RANGE);
            return false;
        }
        input_pos_ = fmodf_pos(input_pos_, *pos_wrap);
    }

    // 按 input_mode 生成本周期的 setpoint
    switch (config_.input_mode) {
        case INPUT_MODE_INACTIVE: {
            // 保持上一周期的 setpoint，不跟随输入
        } break;
        case INPUT_MODE_PASSTHROUGH: {
            // 直通：三个给定原样下传，不做任何平滑
            pos_setpoint_ = input_pos_;
            vel_setpoint_ = input_vel_;
            torque_setpoint_ = input_torque_; 
        } break;
        case INPUT_MODE_VEL_RAMP: {
            // 每个周期最多把速度给定改变 vel_ramp_rate * current_meas_period，
            // 由“速度差 / 周期”反推需要的加速度，再乘惯量作为转矩前馈
            float max_step_size = std::abs(current_meas_period * config_.vel_ramp_rate);
            float full_step = input_vel_ - vel_setpoint_;
            float step = std::clamp(full_step, -max_step_size, max_step_size);

            vel_setpoint_ += step;
            torque_setpoint_ = (step / current_meas_period) * config_.inertia;
        } break;
        case INPUT_MODE_TORQUE_RAMP: {
            // 转矩给定按 torque_ramp_rate 限斜率，避免电流指令阶跃
            float max_step_size = std::abs(current_meas_period * config_.torque_ramp_rate);
            float full_step = input_torque_ - torque_setpoint_;
            float step = std::clamp(full_step, -max_step_size, max_step_size);

            torque_setpoint_ += step;
        } break;
        case INPUT_MODE_POS_FILTER: {
            // 2 阶位置跟踪滤波器：位置/速度双状态，输出加速度
            float delta_pos = input_pos_ - pos_setpoint_; // 位置误差
            if (config_.circular_setpoints) {
                if (!pos_wrap.has_value()) {
                    set_error(ERROR_INVALID_CIRCULAR_RANGE);
                    return false;
                }
                delta_pos = wrap_pm(delta_pos, *pos_wrap);
            }
            float delta_vel = input_vel_ - vel_setpoint_; // 速度误差
            float accel = input_filter_kp_*delta_pos + input_filter_ki_*delta_vel; // 反馈得到的加速度
            torque_setpoint_ = accel * config_.inertia; // 加速度前馈 = 惯量 × 加速度
            vel_setpoint_ += current_meas_period * accel; // 积分得速度
            pos_setpoint_ += current_meas_period * vel_setpoint_; // 再积分得位置
        } break;
        case INPUT_MODE_MIRROR: {
            // 双轴镜像：直接拷贝被跟随轴的实际输出，本轴不做自己的位置/速度闭环
            if (config_.axis_to_mirror < AXIS_COUNT) {
                std::optional<float> other_pos = axes[config_.axis_to_mirror].encoder_.pos_estimate_.present();
                std::optional<float> other_vel = axes[config_.axis_to_mirror].encoder_.vel_estimate_.present();
                std::optional<float> other_torque = axes[config_.axis_to_mirror].controller_.torque_output_.present();

                if (!other_pos.has_value() || !other_vel.has_value() || !other_torque.has_value()) {
                    set_error(ERROR_INVALID_ESTIMATE);
                    return false;
                }

                pos_setpoint_ = *other_pos * config_.mirror_ratio;
                vel_setpoint_ = *other_vel * config_.mirror_ratio;
                torque_setpoint_ = *other_torque * config_.torque_mirror_ratio;
            } else {
                set_error(ERROR_INVALID_MIRROR_AXIS);
                return false;
            }
        } break;
        // case INPUT_MODE_MIX_CHANNELS: {
        //     // NOT YET IMPLEMENTED
        // } break;
        case INPUT_MODE_TRAP_TRAJ: {
            if(input_pos_updated_){
                move_to_pos(input_pos_);
                input_pos_updated_ = false;
            }
            // 避免更新未初始化的轨迹：轨迹还没规划过时 Tf_ 是无效值
            if (trajectory_done_)
                break;
            
            if (axis_->trap_traj_.t_ > axis_->trap_traj_.Tf_) {
                // 轨迹走完后切回位置控制，避免 t_ 按周期一直累加导致计数溢出
                config_.control_mode = CONTROL_MODE_POSITION_CONTROL;
                pos_setpoint_ = axis_->trap_traj_.Xf_;
                vel_setpoint_ = 0.0f;
                torque_setpoint_ = 0.0f;
                trajectory_done_ = true;
            } else {
                TrapezoidalTrajectory::Step_t traj_step = axis_->trap_traj_.eval(axis_->trap_traj_.t_);
                pos_setpoint_ = traj_step.Y;
                vel_setpoint_ = traj_step.Yd;
                torque_setpoint_ = traj_step.Ydd * config_.inertia; // 加速度前馈
                axis_->trap_traj_.t_ += current_meas_period;
            }
            anticogging_pos_estimate = pos_setpoint_; // 齿槽前馈用 setpoint 而不是实测位置，避免滞后
        } break;
        case INPUT_MODE_TUNING: {
            // 注入正弦扫频信号，用于频响测试：位置用 sin、速度用 cos、转矩用 -sin
            autotuning_phase_ = wrap_pm_pi(autotuning_phase_ + (2.0f * M_PI * autotuning_.frequency * current_meas_period));
            float c = our_arm_cos_f32(autotuning_phase_);
            float s = our_arm_sin_f32(autotuning_phase_);
            pos_setpoint_ = input_pos_ + autotuning_.pos_amplitude * s; // 未启用 cos 分量（pos_amp_c * c）
            vel_setpoint_ = input_vel_ + autotuning_.vel_amplitude * c;
            torque_setpoint_ = input_torque_ + autotuning_.torque_amplitude * -s;
        } break;
        default: {
            set_error(ERROR_INVALID_INPUT_MODE);
            return false;
        }
        
    }

    // 先限速度给定，防止后面的环追一个不可能达到的目标。
    // vel_setpoint_ 可能来自 PASSTHROUGH、VEL_RAMP、TRAP_TRAJ 或 POS_FILTER。
    if(config_.enable_vel_limit) {
        vel_setpoint_ = std::clamp(vel_setpoint_, -config_.vel_limit, config_.vel_limit);
    }
    // Tlim 由 current_lim、母线电压和温度降额共同决定；转矩给定先做一次粗限幅。
    const float Tlim = axis_->motor_.max_available_torque();
    torque_setpoint_ = std::clamp(torque_setpoint_, -Tlim, Tlim);

    // 位置环（级联外环）：位置误差 × pos_gain 得到速度修正量，叠加到速度前馈上。
    // 位置环只输出“速度给定”，不直接输出转矩；这样位置/速度/电流三层可以独立限幅。
    // TODO 这里用编码器位置还是 PLL 位置尚未定论，目前用 pos_estimate_*
    float gain_scheduling_multiplier = 1.0f;
    float vel_des = vel_setpoint_;
    if (config_.control_mode >= CONTROL_MODE_POSITION_CONTROL) {
        float pos_err;

        if (config_.circular_setpoints) {
            if (!pos_estimate_circular.has_value() || !pos_wrap.has_value()) {
                set_error(ERROR_INVALID_ESTIMATE);
                return false;
            }
            // 把 setpoint 也卷绕回 [0, range)，否则长时间累积会和循环位置比较出错
            pos_setpoint_ = fmodf_pos(pos_setpoint_, *pos_wrap);
            // 循环位置误差，避免跨过 0 点时出现 ±range 的跳变
            pos_err = pos_setpoint_ - *pos_estimate_circular;
            pos_err = wrap_pm(pos_err, *pos_wrap);
        } else {
            if (!pos_estimate_linear.has_value()) {
                set_error(ERROR_INVALID_ESTIMATE);
                return false;
            }
            pos_err = pos_setpoint_ - *pos_estimate_linear;
        }

        // 位置 P 控制：pos_gain 的单位是 (turn/s)/turn，输出直接是速度修正量。
        vel_des += config_.pos_gain * pos_err;
        // 基于位置误差的 V 形增益调度：误差小于 gain_scheduling_width 时按比例降低速度环增益，
        // 减小到位保持时的抖动，但会牺牲一点小误差下的刚度
        float abs_pos_err = std::abs(pos_err);
        if (config_.enable_gain_scheduling && abs_pos_err <= config_.gain_scheduling_width) {
            gain_scheduling_multiplier = abs_pos_err / config_.gain_scheduling_width;
        }
    }

    // 速度给定限幅：位置环输出同样不能超过 vel_limit。
    float vel_lim = config_.vel_limit;
    if (config_.enable_vel_limit) {
        vel_des = std::clamp(vel_des, -vel_lim, vel_lim);
    }

    // 超速故障检查放在控制器里，和 vel_limit 共用同一套阈值，便于一致判断。
    // 注意：这是“实际速度”保护，不是给定限幅；阈值 = vel_limit * vel_limit_tolerance。
    if (config_.enable_overspeed_error) {  // 置 0 可关闭该检查
        if (!vel_estimate.has_value()) {
            set_error(ERROR_INVALID_ESTIMATE);
            return false;
        }
        if (std::abs(*vel_estimate) > config_.vel_limit_tolerance * vel_lim) {
            set_error(ERROR_OVERSPEED);
            return false;
        }
    }

    // TODO: 后续把整个控制器改成以转矩为单位工作
    // ACIM 的转矩/电流比随转子磁链变化，这里按磁链缩放速度环增益
    float vel_gain = config_.vel_gain;
    float vel_integrator_gain = config_.vel_integrator_gain;
    if (axis_->motor_.config_.motor_type == Motor::MOTOR_TYPE_ACIM) {
        float effective_flux = axis_->acim_estimator_.rotor_flux_;
        float minflux = axis_->motor_.config_.acim_gain_min_flux;
        if (std::abs(effective_flux) < minflux)
            effective_flux = std::copysignf(minflux, effective_flux);
        vel_gain /= effective_flux;
        vel_integrator_gain /= effective_flux;
        // TODO: 积分项的单位也一起变了，同样需要缩放。
        //（或者干脆让控制器统一以转矩为单位工作）
    }

    // 速度环：比例 + 积分，输出转矩。
    // P 项提供瞬态刚度，I 项消除稳态误差；两者的单位分别是 N·m/(turn/s) 和 N·m/(turn/s·s)。
    float torque = torque_setpoint_;

    // 标定完成后齿槽补偿才生效：按当前角度查表，把保持转矩作为前馈加上去。
    // 查表时对负的编码器位置也做了处理（-1 等价于 encoder_cpr - 1），避免越界。
    if (anticogging_valid_ && config_.anticogging.anticogging_enabled) {
        if (!anticogging_pos_estimate.has_value()) {
            set_error(ERROR_INVALID_ESTIMATE);
            return false;
        }
        float anticogging_pos = *anticogging_pos_estimate / axis_->encoder_.getCoggingRatio();
        torque += config_.anticogging.cogging_map[std::clamp(mod((int)anticogging_pos, 3600), 0, 3600)];
    }

    float v_err = 0.0f;
    if (config_.control_mode >= CONTROL_MODE_VELOCITY_CONTROL) {
        if (!vel_estimate.has_value()) {
            set_error(ERROR_INVALID_ESTIMATE);
            return false;
        }

        v_err = vel_des - *vel_estimate;
        torque += (vel_gain * gain_scheduling_multiplier) * v_err;

        // 积分项在限幅之前累加；是否继续累加取决于下一步的饱和判断
        torque += vel_integrator_torque_;
    }

    // 电流（转矩）模式下也做速度限制，防止外力反拖导致超速
    if (config_.control_mode < CONTROL_MODE_VELOCITY_CONTROL && config_.enable_torque_mode_vel_limit) {
        if (!vel_estimate.has_value()) {
            set_error(ERROR_INVALID_ESTIMATE);
            return false;
        }
        torque = limitVel(config_.vel_limit, *vel_estimate, vel_gain, torque);
    }

    // 转矩限幅：限制到电机当前可用的最大转矩（受 current_lim、母线电压等影响）。
    // 这里的 limited 标志还会用于速度积分器的抗饱和。
    bool limited = false;
    if (torque > Tlim) {
        limited = true;
        torque = Tlim;
    }
    if (torque < -Tlim) {
        limited = true;
        torque = -Tlim;
    }

    // 速度积分器：是否累加取决于控制模式和是否已经饱和（抗积分饱和）。
    // 饱和时不再积分，并按 0.99 缓慢释放，避免退出饱和后严重过冲。
    if (config_.control_mode < CONTROL_MODE_VELOCITY_CONTROL) {
        // 纯转矩/电流模式不用速度积分，清零以免切回速度模式时带着旧值
        vel_integrator_torque_ = 0.0f;
    } else {
        if (limited) {
            // TODO 衰减系数固定为 0.99，后续做成可配置
            vel_integrator_torque_ *= 0.99f;
        } else {
            vel_integrator_torque_ += ((vel_integrator_gain * gain_scheduling_multiplier) * current_meas_period) * v_err;
        }
        // 积分限幅，防止长时间饱和后积分越积越大
        vel_integrator_torque_ = std::clamp(vel_integrator_torque_, -config_.vel_integrator_limit, config_.vel_integrator_limit);
    }

    float ideal_electrical_power = 0.0f;
    if (axis_->motor_.config_.motor_type != Motor::MOTOR_TYPE_GIMBAL) {
        ideal_electrical_power = axis_->motor_.current_control_.power_ - \
            SQ(axis_->motor_.current_control_.Iq_measured_) * 1.5f * axis_->motor_.config_.phase_resistance - \
            SQ(axis_->motor_.current_control_.Id_measured_) * 1.5f * axis_->motor_.config_.phase_resistance;
    }
    else {
        ideal_electrical_power = axis_->motor_.current_control_.power_;
    }
    mechanical_power_ += config_.mechanical_power_bandwidth * current_meas_period * (torque * *vel_estimate * M_PI * 2.0f - mechanical_power_);
    electrical_power_ += config_.electrical_power_bandwidth * current_meas_period * (ideal_electrical_power - electrical_power_);

    // 飞车（spinout）检测：机械功率为负说明在制动，而电功率却为正（还在往电机灌能量）。
    // 两者矛盾通常意味着转矩方向和实际转向不符，最常见的原因是编码器偏置标定错误。
    // 两个功率都经过低通滤波，阈值可配置；触发后置 ERROR_SPINOUT_DETECTED 并 disarm。
    if (mechanical_power_ < config_.spinout_mechanical_power_threshold && electrical_power_ > config_.spinout_electrical_power_threshold) {
        set_error(ERROR_SPINOUT_DETECTED);
        return false;
    }

    torque_output_ = torque;

    // TODO: 这里和其余“粘滞”型错误的处理不一致：本周期成功后会把 ERROR_INVALID_ESTIMATE 清掉。
    // 但如果让它也粘滞，正常的“电机标定 + 编码器标定”流程结束时控制器就会
    // 一直停在错误状态，反而更让人困惑，所以暂时保持现状。
    error_ &= ~ERROR_INVALID_ESTIMATE;
    return true;
}
