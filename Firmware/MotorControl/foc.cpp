
#include "foc.hpp"
#include <board.h>

Motor::Error AlphaBetaFrameController::on_measurement(
            std::optional<float> vbus_voltage,
            std::optional<std::array<float, 3>> currents,
            uint32_t input_timestamp) {

    std::optional<float2D> Ialpha_beta;
    
    if (currents.has_value()) {
        // Clarke 变换：三相电流 -> 静止坐标系 alpha/beta（幅值不变形式）
        Ialpha_beta = {
            (*currents)[0],
            one_by_sqrt3 * ((*currents)[1] - (*currents)[2])
        };
    }
    
    return on_measurement(vbus_voltage, Ialpha_beta, input_timestamp);
}

Motor::Error AlphaBetaFrameController::get_output(
            uint32_t output_timestamp, float (&pwm_timings)[3],
            std::optional<float>* ibus) {
    std::optional<float2D> mod_alpha_beta;
    Motor::Error status = get_alpha_beta_output(output_timestamp, &mod_alpha_beta, ibus);
    
    if (status != Motor::ERROR_NONE) {
        return status;
    } else if (!mod_alpha_beta.has_value() || is_nan(mod_alpha_beta->first) || is_nan(mod_alpha_beta->second)) {
        return Motor::ERROR_MODULATION_IS_NAN;
    }

    auto [tA, tB, tC, success] = SVM(mod_alpha_beta->first, mod_alpha_beta->second);
    if (!success) {
        return Motor::ERROR_MODULATION_MAGNITUDE;
    }

    pwm_timings[0] = tA;
    pwm_timings[1] = tB;
    pwm_timings[2] = tC;

    return Motor::ERROR_NONE;
}

void FieldOrientedController::reset() {
    v_current_control_integral_d_ = 0.0f;
    v_current_control_integral_q_ = 0.0f;
    vbus_voltage_measured_ = std::nullopt;
    Ialpha_beta_measured_ = std::nullopt;
    power_ = 0.0f;
}

Motor::Error FieldOrientedController::on_measurement(
        std::optional<float> vbus_voltage, std::optional<float2D> Ialpha_beta,
        uint32_t input_timestamp) {
    // 只做缓存：测量值真正被使用是在 get_alpha_beta_output()，届时 update()
    // 已经取到本周期的相位与给定值，可以和这份电流数据配对计算。
    i_timestamp_ = input_timestamp;
    vbus_voltage_measured_ = vbus_voltage;
    Ialpha_beta_measured_ = Ialpha_beta;

    return Motor::ERROR_NONE;
}

/*
FOC 电流环（每个 PWM 更新周期执行一次）：
  1. Clarke：Ialpha = IphA，Ibeta = (IphB - IphC) / sqrt(3)
  2. Park：  Idq = R(theta_i) * Ialpha_beta，theta_i 补偿到电流采样时刻
  3. PI：    Vdq = Vdq_ff + Kp * (Idq* - Idq) + integral
  4. 调制：  mod_dq = Vdq / (2/3 * Vbus)
  5. 限幅：  |mod| <= 0.8 * sqrt(3)/2；超限时等比缩小，积分项乘 0.99
  6. 逆 Park：mod_alpha_beta = R(theta_out) * mod_dq，theta_out 补偿到 PWM 输出时刻
  7. SVM：   mod_alpha_beta -> 三相占空比
  单位：电流 A，电压 V，角度 rad，调制量无量纲。
*/
ODriveIntf::MotorIntf::Error FieldOrientedController::get_alpha_beta_output(
        uint32_t output_timestamp, std::optional<float2D>* mod_alpha_beta,
        std::optional<float>* ibus) {

    if (!vbus_voltage_measured_.has_value() || !Ialpha_beta_measured_.has_value()) {
        // FOC 还没同时拿到电流和母线电压测量，无法闭合电流环。
        return Motor::ERROR_CONTROLLER_INITIALIZING;
    } else if (abs((int32_t)(i_timestamp_ - ctrl_timestamp_)) > MAX_CONTROL_LOOP_UPDATE_TO_CURRENT_UPDATE_DELTA) {
        // 控制环时间戳与电流采样时间戳相差太远：数据已经过期，不能再用。
        return Motor::ERROR_BAD_TIMING;
    }

    // TODO: 若 PWM 更新频率高于电流采样频率，可复用上一拍的 mod_d、mod_q，
    // 避免重复计算。

    if (!Vdq_setpoint_.has_value()) {
        return Motor::ERROR_UNKNOWN_VOLTAGE_COMMAND;
    } else if (!phase_.has_value() || !phase_vel_.has_value()) {
        return Motor::ERROR_UNKNOWN_PHASE_ESTIMATE;
    } else if (!vbus_voltage_measured_.has_value()) {
        return Motor::ERROR_UNKNOWN_VBUS_VOLTAGE;
    }

    auto [Vd, Vq] = *Vdq_setpoint_;
    float phase = *phase_;
    float phase_vel = *phase_vel_;
    float vbus_voltage = *vbus_voltage_measured_;

    std::optional<float2D> Idq;

    // Park 变换：把 alpha/beta 电流旋到 dq 轴。
    // 电流是在 i_timestamp_ 时刻采到的，而相位估计对应 ctrl_timestamp_，
    // 因此先用 phase_vel 把相位补偿到采样时刻，否则高速下 dq 分解会整体偏转。
    if (Ialpha_beta_measured_.has_value()) {
        auto [Ialpha, Ibeta] = *Ialpha_beta_measured_;
        float I_phase = phase + phase_vel * ((float)(int32_t)(i_timestamp_ - ctrl_timestamp_) / (float)TIM_1_8_CLOCK_HZ);
        float c_I = our_arm_cos_f32(I_phase);
        float s_I = our_arm_sin_f32(I_phase);
        Idq = {
            c_I * Ialpha + s_I * Ibeta,
            c_I * Ibeta - s_I * Ialpha
        };
        Id_measured_ += I_measured_report_filter_k_ * (Idq->first - Id_measured_);
        Iq_measured_ += I_measured_report_filter_k_ * (Idq->second - Iq_measured_);
    } else {
        Id_measured_ = 0.0f;
        Iq_measured_ = 0.0f;
    }


    // 调制量到相电压的换算：SVM 的线性区对应相电压幅值 2/3*Vbus。
    // mod_dq 是归一化后的电压向量，最终由 SVM 转成三相占空比。
    float mod_to_V = (2.0f / 3.0f) * vbus_voltage; // 调制量 -> 相电压幅值
    float V_to_mod = 1.0f / mod_to_V;               // 电压 -> 调制量
    float mod_d;
    float mod_q;

    if (enable_current_control_) {
        // 电流控制模式：PI 输出与电压前馈叠加

        if (!pi_gains_.has_value()) {
            return Motor::ERROR_UNKNOWN_GAINS;
        } else if (!Idq.has_value()) {
            return Motor::ERROR_UNKNOWN_CURRENT_MEASUREMENT;
        } else if (!Idq_setpoint_.has_value()) {
            return Motor::ERROR_UNKNOWN_CURRENT_COMMAND;
        }

        auto [p_gain, i_gain] = *pi_gains_;
        auto [Id, Iq] = *Idq;
        auto [Id_setpoint, Iq_setpoint] = *Idq_setpoint_;

        // 电流误差：d 轴通常维持 id*=0（不产生转矩），q 轴负责转矩。
        float Ierr_d = Id_setpoint - Id;
        float Ierr_q = Iq_setpoint - Iq;
        if (motor_audio_loop_) {
            const auto target = motor_audio_loop_->target;
            if (signal_injection::is_voltage(target)) {
                if (!motor_audio_loop_->valid_direct_current(Id, Iq)) {
                    return Motor::ERROR_CURRENT_LIMIT_VIOLATION;
                }
                // Keep the orthogonal axis regulated to zero. The active
                // axis is voltage-driven but still reaches the common limiter.
                if (signal_injection::is_q_axis(target)) {
                    Ierr_q = v_current_control_integral_q_ = 0.0f;
                } else {
                    Ierr_d = v_current_control_integral_d_ = 0.0f;
                }
            }
            motor_audio_loop_->condition(Ierr_d, Ierr_q, p_gain, i_gain);
        }

        // 电流 PI：Vdq = Vdq_ff + Kp*误差 + 积分项。
        // 这一模式下 V{d,q}_setpoint 是 Motor::update() 算出的电压前馈；
        // 积分项用 V 表示，累加量是 i_gain * 误差 * 控制周期。
        mod_d = V_to_mod * (Vd + v_current_control_integral_d_ + Ierr_d * p_gain);
        mod_q = V_to_mod * (Vq + v_current_control_integral_q_ + Ierr_q * p_gain);

        // 电压矢量限幅：SVM 线性区上限是 sqrt3/2，这里只用其 80% 留裕量
        // （死区、采样时刻偏差等）；超限时 dq 电压等比缩放，并让积分器略微回退，
        // 避免饱和期间积分继续累积、退出饱和后严重过冲。
        // TODO: 把最大调制比做成可配置项
        float mod_scalefactor = 0.80f * sqrt3_by_2 * 1.0f / std::sqrt(mod_d * mod_d + mod_q * mod_q);
        if (mod_scalefactor < 1.0f) {
            mod_d *= mod_scalefactor;
            mod_q *= mod_scalefactor;
            // TODO: 把衰减系数做成可配置项
            v_current_control_integral_d_ *= 0.99f;
            v_current_control_integral_q_ *= 0.99f;
        } else {
            v_current_control_integral_d_ += Ierr_d * (i_gain * current_meas_period);
            v_current_control_integral_q_ += Ierr_q * (i_gain * current_meas_period);
        }
        if (motor_audio_loop_) {
            motor_audio_loop_->feedback = {Id, Iq, mod_d * mod_to_V, mod_q * mod_to_V,
                                           mod_scalefactor < 1.0f, true};
        }

    } else {
        // 电压控制模式：直接把 Vd、Vq 给定换算成调制量（用于云台电机等）
        mod_d = V_to_mod * Vd;
        mod_q = V_to_mod * Vq;
    }

    // 反 Park 变换：把 dq 调制量旋回静止坐标系。
    // 同样要做相位补偿，这次补到 output_timestamp（PWM 输出实际起作用的时间窗中点）。
    // 电流采样和 PWM 输出不在同一时刻，两次相位补偿是低速/高速都能正确换相的关键。
    float pwm_phase = phase + phase_vel * ((float)(int32_t)(output_timestamp - ctrl_timestamp_) / (float)TIM_1_8_CLOCK_HZ);
    float c_p = our_arm_cos_f32(pwm_phase);
    float s_p = our_arm_sin_f32(pwm_phase);
    float mod_alpha = c_p * mod_d - s_p * mod_q;
    float mod_beta = c_p * mod_q + s_p * mod_d;

    // 把最终施加的电压（静止坐标系）报告出去，供无感估计器使用。
    // 这里是“电压给定”而不是实测相电压；无感估计器用它和实测电流一起估磁链。
    final_v_alpha_ = mod_to_V * mod_alpha;
    final_v_beta_ = mod_to_V * mod_beta;

    *mod_alpha_beta = {mod_alpha, mod_beta};

    if (Idq.has_value()) {
        auto [Id, Iq] = *Idq;
        // 母线电流估算：假设功率守恒，把 dq 轴的视在功率折算成母线侧电流
        *ibus = mod_d * Id + mod_q * Iq;
        power_ = vbus_voltage * (*ibus).value();
    }
    
    return Motor::ERROR_NONE;
}

void FieldOrientedController::update(uint32_t timestamp) {
    CRITICAL_SECTION() {
        ctrl_timestamp_ = timestamp;
        enable_current_control_ = enable_current_control_src_;
        Idq_setpoint_ = Idq_setpoint_src_.present();
        Vdq_setpoint_ = Vdq_setpoint_src_.present();
        phase_ = phase_src_.present();
        phase_vel_ = phase_vel_src_.present();
    }
}
