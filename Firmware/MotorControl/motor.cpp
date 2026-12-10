
#include "motor.hpp"
#include "axis.hpp"
#include "low_level.h"
#include "odrive_main.h"

#include <algorithm>

static constexpr auto CURRENT_ADC_LOWER_BOUND =        (uint32_t)((float)(1 << 12) * CURRENT_SENSE_MIN_VOLT / 3.3f);
static constexpr auto CURRENT_ADC_UPPER_BOUND =        (uint32_t)((float)(1 << 12) * CURRENT_SENSE_MAX_VOLT / 3.3f);

/**
 * @brief 相电阻辨识控制律：调节输出电压，使实际相电流跟踪预设的测试电流。
 *
 * 只在 alpha 轴施加测试电压（beta 轴给定恒为 0），相当于静止测量：转子会
 * 转到与 alpha 轴对齐后停住。积分增益 kI 为硬编码值。
 * 
 * TODO: 这项测量也可以改用 FieldOrientedController 实现。
 */
struct ResistanceMeasurementControlLaw : AlphaBetaFrameController {
    void reset() final {
        test_voltage_ = 0.0f;
        test_mod_ = std::nullopt;
    }

    ODriveIntf::MotorIntf::Error on_measurement(
            std::optional<float> vbus_voltage,
            std::optional<float2D> Ialpha_beta,
            uint32_t input_timestamp) final {

        if (Ialpha_beta.has_value()) {
            actual_current_ = Ialpha_beta->first;
            test_voltage_ += (kI * current_meas_period) * (target_current_ - actual_current_);
            I_beta_ += (kIBetaFilt * current_meas_period) * (Ialpha_beta->second - I_beta_);
        } else {
            actual_current_ = 0.0f;
            test_voltage_ = 0.0f;
        }
    
        if (std::abs(test_voltage_) > max_voltage_) {
            test_voltage_ = NAN;
            return Motor::ERROR_PHASE_RESISTANCE_OUT_OF_RANGE;
        } else if (!vbus_voltage.has_value()) {
            return Motor::ERROR_UNKNOWN_VBUS_VOLTAGE;
        } else {
            float vfactor = 1.0f / ((2.0f / 3.0f) * *vbus_voltage);
            test_mod_ = test_voltage_ * vfactor;
            return Motor::ERROR_NONE;
        }
    }

    ODriveIntf::MotorIntf::Error get_alpha_beta_output(
            uint32_t output_timestamp,
            std::optional<float2D>* mod_alpha_beta,
            std::optional<float>* ibus) final {
        if (!test_mod_.has_value()) {
            return Motor::ERROR_CONTROLLER_INITIALIZING;
        } else {
            *mod_alpha_beta = {*test_mod_, 0.0f};
            *ibus = *test_mod_ * actual_current_;
            return Motor::ERROR_NONE;
        }
    }

    float get_resistance() {
        return test_voltage_ / target_current_;
    }

    float get_Ibeta() {
        return I_beta_;
    }

    const float kI = 1.0f; // [(V/s)/A]
    const float kIBetaFilt = 80.0f;
    float max_voltage_ = 0.0f;
    float actual_current_ = 0.0f;
    float target_current_ = 0.0f;
    float test_voltage_ = 0.0f;
    float I_beta_ = 0.0f; // [A] 低通滤波后的 Ibeta 响应，用来判断三相是否平衡
    std::optional<float> test_mod_ = NAN;
};

/**
 * @brief 相电感辨识控制律：在正、负测试电压之间快速来回切换，通过测量电流纹波
 * 的大小反推出相电感（L = U / (dI/dt)）。
 * 
 * TODO: 该方法隐含假设电流采样与输出电压施加之间是同步的，否则 dI/dt 会算错。
 */
struct InductanceMeasurementControlLaw : AlphaBetaFrameController {
    void reset() final {
        attached_ = false;
    }

    ODriveIntf::MotorIntf::Error on_measurement(
            std::optional<float> vbus_voltage,
            std::optional<float2D> Ialpha_beta,
            uint32_t input_timestamp) final
    {
        if (!Ialpha_beta.has_value()) {
            return {Motor::ERROR_UNKNOWN_CURRENT_MEASUREMENT};
        }

        float Ialpha = Ialpha_beta->first;

        if (attached_) {
            float sign = test_voltage_ >= 0.0f ? 1.0f : -1.0f;
            deltaI_ += -sign * (Ialpha - last_Ialpha_);
        } else {
            start_timestamp_ = input_timestamp;
            attached_ = true;
        }

        last_Ialpha_ = Ialpha;
        last_input_timestamp_ = input_timestamp;

        return Motor::ERROR_NONE;
    }

    ODriveIntf::MotorIntf::Error get_alpha_beta_output(
            uint32_t output_timestamp, std::optional<float2D>* mod_alpha_beta,
            std::optional<float>* ibus) final
    {
        test_voltage_ *= -1.0f;
        float vfactor = 1.0f / ((2.0f / 3.0f) * vbus_voltage);
        *mod_alpha_beta = {test_voltage_ * vfactor, 0.0f};
        *ibus = 0.0f;
        return Motor::ERROR_NONE;
    }

    float get_inductance() {
        // 说明：更严谨的公式还应考虑步长有限带来的离散误差；
        // 不过电流控制环的离散化会把同一个偏差抵消回来
        float dt = (float)(last_input_timestamp_ - start_timestamp_) / (float)TIM_1_8_CLOCK_HZ; // 168MHz 下约 25.6 秒后 32 位时间戳回卷
        return std::abs(test_voltage_) / (deltaI_ / dt);
    }

    // 配置
    float test_voltage_ = 0.0f;

    // 状态
    bool attached_ = false;
    float sign_ = 0;

    // 输出
    uint32_t start_timestamp_ = 0;
    float last_Ialpha_ = NAN;
    uint32_t last_input_timestamp_ = 0;
    float deltaI_ = 0.0f;
};


Motor::Motor(TIM_HandleTypeDef* timer,
             uint8_t current_sensor_mask,
             float shunt_conductance,
             TGateDriver& gate_driver,
             TOpAmp& opamp,
             OnboardThermistorCurrentLimiter& fet_thermistor,
             OffboardThermistorCurrentLimiter& motor_thermistor) :
        timer_(timer),
        current_sensor_mask_(current_sensor_mask),
        shunt_conductance_(shunt_conductance),
        gate_driver_(gate_driver),
        opamp_(opamp),
        fet_thermistor_(fet_thermistor),
        motor_thermistor_(motor_thermistor) {
    apply_config();
    fet_thermistor_.motor_ = this;
    motor_thermistor_.motor_ = this;
}

/**
 * @brief 使能（arm）本电机对应的 PWM 输出。
 *
 * 注意：这里不会立刻让 PWM 真正输出，只是置位标志，等后续定时器事件生效。
 *
 * 时序如下：
 *  - Motor::arm() 置位 is_armed_ 标志；
 *  - 下一次定时器更新事件时，在中断上下文调用 Motor::timer_update_cb()；
 *  - Motor::timer_update_cb() 运行指定的控制律，算出 PWM 值；
 *  - Motor::timer_update_cb() 调用 Motor::apply_pwm_timings()；
 *  - Motor::apply_pwm_timings() 写入比较寄存器并置位 AOE
 *    （automatic output enable，自动输出使能）；
 *  - 再下一次更新事件时，定时器把已配置的值锁存进活动影子寄存器，
 *    同时打开输出。
 *
 * 任何时候调用 Motor::disarm() 都可以中止这一流程。
 *
 * （注：函数名沿用旧版设计，当前实现中该角色由 current_meas_cb() 与
 *  pwm_update_cb() 分担。）
 *
 * @param control_law: 以电流采样频率被调用的控制律。函数必须尽快返回，
 *        保证算出的 PWM 时序在下一次定时器更新事件前已经写好。
 * @returns: 成功返回 true，否则返回 false
 */
bool Motor::arm(PhaseControlLaw<3>* control_law) {
    axis_->mechanical_brake_.release();

    CRITICAL_SECTION() {
        control_law_ = control_law;

        // 复位控制器状态、积分器和给定值，避免把上一次运行（或上一次辨识）的残留量带进来
        axis_->controller_.reset();
        axis_->acim_estimator_.rotor_flux_ = 0.0f;
        if (control_law_) {
            control_law_->reset();
        }

        if (!odrv.config_.enable_brake_resistor || brake_resistor_armed) {
            armed_state_ = 1;
            is_armed_ = true;
        } else {
            error_ |= Motor::ERROR_BRAKE_RESISTOR_DISARMED;
        }
    }

    return true;
}

/**
 * @brief 更新三相 PWM 比较值，除非电机处于 disarm 状态。
 *
 * 若电机已 arm，写入的时序会在下一次更新事件生效（若尚未使能则同时使能），
 * 除非在此之前又被 disarm。
 *
 * @param tentative: 为 true 时这次更新不算作一次“刷新”，不会置位 AOE。
 */
void Motor::apply_pwm_timings(uint16_t timings[3], bool tentative) {
    CRITICAL_SECTION() {
        if (odrv.config_.enable_brake_resistor && !brake_resistor_armed) {
            disarm_with_error(ERROR_BRAKE_RESISTOR_DISARMED);
        }

        TIM_HandleTypeDef* htim = timer_;
        TIM_TypeDef* tim = htim->Instance;
        tim->CCR1 = timings[0];
        tim->CCR2 = timings[1];
        tim->CCR3 = timings[2];
        
        if (!tentative) {
            if (is_armed_) {
                // 置位 AOE（Automatic Output Enable），让 MOE（Master Output Enable）
                // 在下一次更新事件时自动置位，输出从那一刻起才真正加在功率级上。
                tim->BDTR |= TIM_BDTR_AOE;
            }
        }
        
        // 如果在写时序的瞬间恰好发生了一次定时器更新事件，就无法确定影子寄存器
        // 里现在保存的是哪一组值，出于安全必须 disarm 电机。
        // （这同时也能兜住更新中断优先级过低的情况，但正常情况下不应发生）
        //if (__HAL_TIM_GET_FLAG(htim, TIM_FLAG_UPDATE)) {
        //    disarm_with_error(ERROR_CONTROL_DEADLINE_MISSED);
        //}
    }
}

/**
 * @brief 关闭（disarm）电机 PWM。
 *
 * 本函数返回后，可以保证三相都处于浮空状态，并且在再次调用 arm() 之前
 * 不会被重新使能。
 */
bool Motor::disarm(bool* p_was_armed) {
    bool was_armed;
    
    CRITICAL_SECTION() {
        was_armed = is_armed_;
        if (is_armed_) {
            gate_driver_.set_enabled(false);
        }
        is_armed_ = false;
        armed_state_ = 0;
        TIM_HandleTypeDef* timer = timer_;
        timer->Instance->BDTR &= ~TIM_BDTR_AOE; // 清 AOE，防止 PWM 在下一次更新事件自动使能
        __HAL_TIM_MOE_DISABLE_UNCONDITIONALLY(timer);
        control_law_ = nullptr;
    }

    // 必须判断 was_armed，否则 update_brake_current() 与本函数会相互递归调用
    if (was_armed) {
        update_brake_current();
    }

    if (p_was_armed) {
        *p_was_armed = was_armed;
    }

    return true;
}

// @brief 根据相电阻和相电感整定电流环 PI 参数。
// 这两个测量值任意一个变化时都应重新调用本函数。
// 整定思路：把闭环带宽取为 current_control_bandwidth，则
//   p_gain = bandwidth * L（抵消 L 造成的滞后）
//   i_gain = bandwidth * R（零点正好抵消被控对象极点 R/L）
// TODO: 支持按用户请求更新，或通过 hook 自动更新
void Motor::update_current_controller_gains() {
    // 计算电流环增益
    float p_gain = config_.current_control_bandwidth * config_.phase_inductance;
    float plant_pole = config_.phase_resistance / config_.phase_inductance;
    current_control_.pi_gains_ = {p_gain, plant_pole * p_gain};
}

bool Motor::apply_config() {
    config_.parent = this;
    is_calibrated_ = config_.pre_calibrated;
    update_current_controller_gains();
    return true;
}

// @brief 初始化栅极驱动器（DRV8301），并据此计算电流采样链路增益
bool Motor::setup() {
    fet_thermistor_.update();
    motor_thermistor_.update();

    // 先算出精确需要的增益，再向下取整到可选档位：
    // 保证量程不小于请求值；若所有档位都不够，就取最大档位。
    constexpr float kMargin = 0.90f;
    constexpr float max_output_swing = 1.35f; // [V] 放大器输出摆幅
    float max_unity_gain_current = kMargin * max_output_swing * shunt_conductance_; // [A]
    float requested_gain = max_unity_gain_current / config_.requested_current_range; // [V/V]
    
    float actual_gain;
    if (!gate_driver_.config(requested_gain, &actual_gain))
        return false;

    // 电流环用的换算系数：放大器输出电压 -> 相电流
    phase_current_rev_gain_ = 1.0f / actual_gain;
    // 把所有电流给定都限制到硬件真正可用的量程内
    max_allowed_current_ = max_unity_gain_current * phase_current_rev_gain_;

    max_dc_calib_ = 0.1f * max_allowed_current_;

    if (!gate_driver_.init())
        return false;

    return true;
}

// 记录错误码并立即 disarm。
// 除本电机的 error_ 外，还会置位 Axis::ERROR_MOTOR_FAILED，使轴状态机、
// 错误引脚和上位机都能看到这是一次电机级故障。
void Motor::disarm_with_error(Motor::Error error){
    error_ |= error;
    axis_->error_ |= Axis::ERROR_MOTOR_FAILED;
    last_error_time_ = odrv.n_evt_control_loop_ * current_meas_period;
    disarm();
}

// 每个控制周期检查栅极驱动器和两路热敏电阻：任何一项不通过都立刻 disarm，
// 并把错误向上传播到 Axis（ERROR_MOTOR_FAILED）。
bool Motor::do_checks(uint32_t timestamp) {
    gate_driver_.do_checks();

    if (!gate_driver_.is_ready()) {
        disarm_with_error(ERROR_DRV_FAULT);
        return false;
    }
    if (!motor_thermistor_.do_checks()) {
        disarm_with_error(ERROR_MOTOR_THERMISTOR_OVER_TEMP);
        return false;
    }
    if (!fet_thermistor_.do_checks()) {
        disarm_with_error(ERROR_FET_THERMISTOR_OVER_TEMP);
        return false;
    }
    return true;
}

float Motor::effective_current_lim() {
    // 配置的电流上限
    float current_lim = config_.current_lim;
    // 硬件能力上限：云台电机是电压控制，按母线电压折算；其余按电流采样量程
    if (axis_->motor_.config_.motor_type == Motor::MOTOR_TYPE_GIMBAL) {
        current_lim = std::min(current_lim, 0.98f*one_by_sqrt3*vbus_voltage); // 云台电机为电压控制
    } else {
        current_lim = std::min(current_lim, axis_->motor_.max_allowed_current_);
    }

    // 叠加热敏限流器：温度越高返回的上限越低，实现 FET/电机的温度降额
    current_lim = std::min(current_lim, motor_thermistor_.get_current_limit(config_.current_lim));
    current_lim = std::min(current_lim, fet_thermistor_.get_current_limit(config_.current_lim));
    effective_current_lim_ = current_lim;

    return effective_current_lim_;
}

// 返回电机当前可用的最大转矩。
// 注意：对 ACIM（异步电机）来说，转子磁链未建立时允许可用转矩为 0。
float Motor::max_available_torque() {
    if (config_.motor_type == Motor::MOTOR_TYPE_ACIM) {
        float max_torque = effective_current_lim_ * config_.torque_constant * axis_->acim_estimator_.rotor_flux_;
        max_torque = std::clamp(max_torque, 0.0f, config_.torque_lim);
        return max_torque;
    } else {
        float max_torque = effective_current_lim_ * config_.torque_constant;
        max_torque = std::clamp(max_torque, 0.0f, config_.torque_lim);
        return max_torque;
    }
}

std::optional<float> Motor::phase_current_from_adcval(uint32_t ADCValue) {
    // 数据流：ADC 码值（12 bit，中点 1<<11）-> 放大器输出电压 -> 分流电阻电压 -> 相电流
    // 先确认读数没有贴近电流传感器的硬件极限，避免把饱和/削顶值当成真实电流
    if (ADCValue < CURRENT_ADC_LOWER_BOUND || ADCValue > CURRENT_ADC_UPPER_BOUND) {
        error_ |= ERROR_CURRENT_SENSE_SATURATION;
        return std::nullopt;
    }

    int adcval_bal = (int)ADCValue - (1 << 11);
    float amp_out_volt = (3.3f / (float)(1 << 12)) * (float)adcval_bal;
    float shunt_volt = amp_out_volt * phase_current_rev_gain_;
    float current = shunt_volt * shunt_conductance_;
    return current;
}

//--------------------------------
// 测量与校准
//--------------------------------

// TODO: 用 Ibeta 的平衡度检查电机接线是否良好
bool Motor::measure_phase_resistance(float test_current, float max_voltage) {
    ResistanceMeasurementControlLaw control_law;
    control_law.target_current_ = test_current;
    control_law.max_voltage_ = max_voltage;

    arm(&control_law);

    // 最多等待约 3000 ms：测量期间轴应保持 AXIS_STATE_UNDEFINED 且电机保持 arm；
    // 一旦状态被切走或被 disarm（过流、欠压、时序错误等）就提前退出。
    for (size_t i = 0; i < 3000; ++i) {
        if (!((axis_->requested_state_ == Axis::AXIS_STATE_UNDEFINED) && axis_->motor_.is_armed_)) {
            break;
        }
        osDelay(1);
    }

    bool success = is_armed_; // 期间被 disarm 则视为测量失败

    //// 给电机断电
    //if (!enqueue_voltage_timings(motor, 0.0f, 0.0f))
    //    return false; // 错误由 enqueue_voltage_timings 内部设置

    disarm();

    config_.phase_resistance = control_law.get_resistance();
    if (is_nan(config_.phase_resistance)) {
        // TODO: 此时电机已经被 disarm。这个错误只与本次测量和测量结果有关，
        // 本应只作为函数的返回值，而不该升级成持久错误标志。
        disarm_with_error(ERROR_PHASE_RESISTANCE_OUT_OF_RANGE);
        success = false;
    }

    // 理想情况下三相电流之和为 0，因此 Ibeta 应接近 0；
    // 若明显不为 0，说明接线、采样或电机本身有问题（例如缺相）。
    float I_beta = control_law.get_Ibeta();
    if (is_nan(I_beta) || (abs(I_beta) / test_current) > 0.2f) {
        disarm_with_error(ERROR_UNBALANCED_PHASES);
        success = false;
    }

    return success;
}


bool Motor::measure_phase_inductance(float test_voltage) {
    InductanceMeasurementControlLaw control_law;
    control_law.test_voltage_ = test_voltage;

    arm(&control_law);

    // 最多等待约 1250 ms，退出条件与电阻测量相同。
    for (size_t i = 0; i < 1250; ++i) {
        if (!((axis_->requested_state_ == Axis::AXIS_STATE_UNDEFINED) && axis_->motor_.is_armed_)) {
            break;
        }
        osDelay(1);
    }

    bool success = is_armed_;

    //// 给电机断电
    //if (!enqueue_voltage_timings(motor, 0.0f, 0.0f))
    //    return false; // 错误由 enqueue_voltage_timings 内部设置

    disarm();

    config_.phase_inductance = control_law.get_inductance();
    
    // TODO: 这里的上下限暂时是经验值
    if (!(config_.phase_inductance >= 2e-6f && config_.phase_inductance <= 4000e-6f)) {
        error_ |= ERROR_PHASE_INDUCTANCE_OUT_OF_RANGE;
        success = false;
    }

    return success;
}


// TODO: 电机校准本应只是一个工具函数，由用户在界面上显式请求时才调用；
// 参数从入参传入，测量结果作为返回值返回，而不是直接改写 config。
bool Motor::run_calibration() {
    // 辨识顺序：先测相电阻，再测相电感；两者都成功后必须重新整定电流环增益
    // （current_control_bandwidth 下的 PI 参数直接由 R、L 决定）。
    float R_calib_max_voltage = config_.resistance_calib_max_voltage;
    if (config_.motor_type == MOTOR_TYPE_HIGH_CURRENT
        || config_.motor_type == MOTOR_TYPE_ACIM) {
        if (!measure_phase_resistance(config_.calibration_current, R_calib_max_voltage))
            return false;
        if (!measure_phase_inductance(R_calib_max_voltage))
            return false;
    } else if (config_.motor_type == MOTOR_TYPE_GIMBAL) {
        // 云台电机是电压控制，不需要辨识 R/L
    } else {
        return false;
    }

    update_current_controller_gains();
    
    is_calibrated_ = true;
    return true;
}

/*
转矩到电流（每个 8 kHz 周期执行一次）：
  tau -> iq* = tau / Kt
  PMSM：id* = 0；ACIM：id* 由磁链/自励磁逻辑给出。
  电流圆限幅：id* 先限幅，iq* 再限制在 sqrt(i_lim^2 - id^2)。
  可选电压前馈：
    vd_ff = R*id - w_e*L*iq
    vq_ff = R*iq + w_e*L*id + w_e*lambda_m
  其中 lambda_m ≈ (2/3)*Kt/pole_pairs，w_e 为电角速度。
  Gimbal：把 (id, iq) 当作电压给定，跳过电流 PI。
  单位：转矩 N·m，电流 A，电压 V，电角度 rad/s。
*/
void Motor::update(uint32_t timestamp) {
    // 读取转矩给定（一般来自 Controller::torque_output_），再乘 direction_ 统一到电机正方向
    std::optional<float> maybe_torque = torque_setpoint_src_.present();
    if (!maybe_torque.has_value()) {
        error_ |= ERROR_UNKNOWN_TORQUE;
        return;
    }
    float torque = direction_ * *maybe_torque;

    // 取上一拍的 Id/Iq 给定：iq 每拍都会由转矩重新算出，id 则沿用上一拍
    // （ACIM 的励磁分量需要连续，PM 电机下 id 一般保持为 0）。
    auto [id, iq] = Idq_setpoint_.previous()
                     .value_or(float2D{0.0f, 0.0f});
    // 取本拍生效的电流上限（已含硬件量程和温度降额）。
    // 注意这是“相电流”上限，不是 12V 电源的输入电流。
    float ilim = axis_->motor_.effective_current_lim_;

    // ACIM 的自动励磁：用上一拍的 |Iq| 作为 id 的跟踪目标。上一拍的 Iq 已经过
    // 2-范数限幅，因此一定是一个可实现的电流，不会让励磁分量把额度吃光。
    if ((axis_->motor_.config_.motor_type == Motor::MOTOR_TYPE_ACIM) && config_.acim_autoflux_enable) {
        float abs_iq = std::abs(iq);
        float gain = abs_iq > id ? config_.acim_autoflux_attack_gain : config_.acim_autoflux_decay_gain;
        id += gain * (abs_iq - id) * current_meas_period;
        id = std::clamp(id, config_.acim_autoflux_min_Id, 0.9f * ilim); // 给 Iq 预留 10% 电流额度
    } else {
        id = std::clamp(id, -ilim*0.99f, ilim*0.99f); // 给 Iq 预留 1% 电流额度，避免数值问题
    }

    // 转矩给定换算成 q 轴电流给定：iq = torque / Kt
    // ACIM 的转矩还正比于转子磁链，所以分母用 max(rotor_flux, acim_gain_min_flux) 防止除零
    if (axis_->motor_.config_.motor_type == Motor::MOTOR_TYPE_ACIM) {
        iq = torque / (axis_->motor_.config_.torque_constant * std::max(axis_->acim_estimator_.rotor_flux_, config_.acim_gain_min_flux));
    } else {
        iq = torque / axis_->motor_.config_.torque_constant;
    }

    // 2-范数限幅：保证 sqrt(Id^2 + Iq^2) <= ilim；Id（励磁分量）优先，剩余额度给 Iq
    float iq_lim_sqr = SQ(ilim) - SQ(id);
    float Iq_lim = (iq_lim_sqr <= 0.0f) ? 0.0f : sqrt(iq_lim_sqr);
    iq = std::clamp(iq, -Iq_lim, Iq_lim);

    // 云台电机走电压控制，不使用电流给定（Vdq 在函数末尾单独给出），因此跳过这里。
    // 常规 PMSM 下 id* 通常为 0，iq* 与转矩成正比；ACIM 的 id* 负责励磁。
    if (axis_->motor_.config_.motor_type != Motor::MOTOR_TYPE_GIMBAL) {
        Idq_setpoint_ = {id, iq};
    }

    // 这个 update 调用的位置有点别扭：它依赖本拍的 Id、Iq 给定，但输出的
    // 相速度又是本函数后面算前馈时要用的量。
    // 更干净的做法是把前馈计算从这里拆出去，做成独立组件。
    MEASURE_TIME(axis_->task_times_.acim_estimator_update)
        axis_->acim_estimator_.update(timestamp);

    float vd = 0.0f;
    float vq = 0.0f;

    std::optional<float> phase_vel = phase_vel_src_.present();

    // 电压前馈（R*I 与 w*L*I 项）：直接给出稳态所需电压，让电流 PI 只负责
    // 补偿误差，从而减小相位滞后、提高可用带宽。
    // 交叉项符号来自 dq 轴电压方程：vd 含 -w*L*iq，vq 含 +w*L*id。
    // 这里的 L 使用单一的 phase_inductance，强凸极电机（Ld != Lq）需要另行修正。
    if (config_.R_wL_FF_enable) {
        if (!phase_vel.has_value()) {
            error_ |= ERROR_UNKNOWN_PHASE_VEL;
            return;
        }

        vd -= *phase_vel * config_.phase_inductance * iq;
        vq += *phase_vel * config_.phase_inductance * id;
        vd += config_.phase_resistance * id;
        vq += config_.phase_resistance * iq;
    }

    // 反电动势前馈：磁链 λm = (2/3)*Kt/pole_pairs，乘以电角速度得到
    // q 轴反电动势（幅值不变 Clarke 变换下的峰值），提前补偿掉。
    // 开启后 vq 不再完全依赖电流 PI 去“追”反电动势，高速时相位滞后更小。
    if (config_.bEMF_FF_enable) {
        if (!phase_vel.has_value()) {
            error_ |= ERROR_UNKNOWN_PHASE_VEL;
            return;
        }

        vq += *phase_vel * (2.0f/3.0f) * (config_.torque_constant / config_.pole_pairs);
    }
    
    if (axis_->motor_.config_.motor_type == Motor::MOTOR_TYPE_GIMBAL) {
        // 云台电机按电压控制：把电流给定直接当作电压给定，叠加在前馈上。
        // 此时 id/iq 的物理含义是“电压”，不是电流。
        Vdq_setpoint_ = {vd + id, vq + iq};
    } else {
        // 常规 PMSM/ACIM：Vdq 是电流 PI 的前馈项，最终电压由 FOC 的电流环补足。
        Vdq_setpoint_ = {vd, vq};
    }
}


/**
 * @brief 电流采样完成时调用（由底层硬件定时器的更新事件触发）。
 *
 * 这是电流环的“采样半拍”：先扣掉电流传感器零偏，再做系统级保护检查，
 * 最后把相电流交给当前控制律。控制律通常只在这里缓存测量值，
 * 真正的电压/PWM 计算发生在 pwm_update_cb() 里。
 *
 * 说明：v3.x 硬件是两分流采样，只测 B、C 两相，A 相由板级代码按
 * iA = -iB - iC 重建后再传进来，所以这里拿到的三相数据在时间上是对齐的。
 */
void Motor::current_meas_cb(uint32_t timestamp, std::optional<Iph_ABC_t> current) {
    // TODO: 这里和平台相关（当前假定按 TIM1/TIM8 的更新周期采样）
    //const float current_meas_period = static_cast<float>(2 * TIM_1_8_PERIOD_CLOCKS * (TIM_1_8_RCR + 1)) / TIM_1_8_CLOCK_HZ;
    TaskTimerContext tmr{axis_->task_times_.current_sense};

    n_evt_current_measurement_++;

    // 零偏校准需要足够的收敛时间，且三相偏置都要落在合理范围内才可信
    bool dc_calib_valid = (dc_calib_running_since_ >= config_.dc_calib_tau * 7.5f)
                       && (abs(DC_calib_.phA) < max_dc_calib_)
                       && (abs(DC_calib_.phB) < max_dc_calib_)
                       && (abs(DC_calib_.phC) < max_dc_calib_);

    // 刚 arm 的头两拍，硬件输出尚未来得及真正使能，读数不可信，先按 0 处理
    if (armed_state_ == 1 || armed_state_ == 2) {
        current_meas_ = {0.0f, 0.0f, 0.0f};
        armed_state_ += 1;
    } else if (current.has_value() && dc_calib_valid) {
        current_meas_ = {
            current->phA - DC_calib_.phA,
            current->phB - DC_calib_.phB,
            current->phC - DC_calib_.phC
        };
    } else {
        current_meas_ = std::nullopt;
    }

    // 运行系统级检查（过压/欠压等）。
    // 本函数内部可能已经 disarm 电机；此时本回调仍会继续执行到结尾，
    // 但已经不会影响 PWM 输出。
    odrv.do_fast_checks();

    if (current_meas_.has_value()) {
        // 检查电流是否越限。若 Ia + Ib + Ic == 0 成立，则有：
        // Inorm^2 = Id^2 + Iq^2 = Ialpha^2 + Ibeta^2 = 2/3 * (Ia^2 + Ib^2 + Ic^2)
        float Itrip = effective_current_lim_ + config_.current_lim_margin;
        float Inorm_sq = 2.0f / 3.0f * (SQ(current_meas_->phA)
                                      + SQ(current_meas_->phB)
                                      + SQ(current_meas_->phC));

        // 权宜之计：辨识过程中如果也按这个阈值保护，电机转到“磁链对准 I_alpha”
        // 的瞬间会短暂过冲而误触发，因此校准阶段先不判这一项。
        if (Inorm_sq > SQ(Itrip)) {
            disarm_with_error(ERROR_CURRENT_LIMIT_VIOLATION);
        }
    } else if (is_armed_) {
        // 拿不到电流就没法做限流保护；为了安全先 disarm。
        // 理论上若当前没有生效的电流限制，也可以继续运行。
        disarm_with_error(ERROR_UNKNOWN_CURRENT_MEASUREMENT);
    }

    if (control_law_) {
        Error err = control_law_->on_measurement(vbus_voltage,
                            current_meas_.has_value() ?
                                std::make_optional(std::array<float, 3>{current_meas_->phA, current_meas_->phB, current_meas_->phC})
                                : std::nullopt,
                            timestamp);
        if (err != ERROR_NONE) {
            disarm_with_error(err);
        }
    }
}

/**
 * @brief 电流传感器零偏（DC 校准）回调。
 *
 * 在 PWM 零矢量（下桥导通、相电流应为 0）的采样点上累计读数，用一阶低通
 * 得到每相零偏 DC_calib_。零偏必须在每次上电后重新收敛，否则小电流时会
 * 出现明显的测量偏差。
 */
void Motor::dc_calib_cb(uint32_t timestamp, std::optional<Iph_ABC_t> current) {
    const float dc_calib_period = static_cast<float>(2 * TIM_1_8_PERIOD_CLOCKS * (TIM_1_8_RCR + 1)) / TIM_1_8_CLOCK_HZ;
    TaskTimerContext tmr{axis_->task_times_.dc_calib};

    if (current.has_value()) {
        const float calib_filter_k = std::min(dc_calib_period / config_.dc_calib_tau, 1.0f);
        DC_calib_.phA += (current->phA - DC_calib_.phA) * calib_filter_k;
        DC_calib_.phB += (current->phB - DC_calib_.phB) * calib_filter_k;
        DC_calib_.phC += (current->phC - DC_calib_.phC) * calib_filter_k;
        dc_calib_running_since_ += dc_calib_period;
    } else {
        DC_calib_.phA = 0.0f;
        DC_calib_.phB = 0.0f;
        DC_calib_.phC = 0.0f;
        dc_calib_running_since_ = 0.0f;
    }
}


/**
 * @brief 每个 PWM 周期调用：让控制律算出占空比、写入定时器，并估算母线电流。
 *
 * 这是电流环的“输出半拍”：控制律用本周期 on_measurement() 刚缓存的电流值
 * 和最新的相位/速度给定完成 PI 与坐标变换，得到三相占空比；换算成 CCR 比较值
 * 后交给定时器影子寄存器（在下一次更新事件生效）。随后用算出的 I_bus 更新
 * 制动电阻占空比和系统限流。
 */
void Motor::pwm_update_cb(uint32_t output_timestamp) {
    TaskTimerContext tmr{axis_->task_times_.pwm_update};
    n_evt_pwm_update_++;

    Error control_law_status = ERROR_CONTROLLER_FAILED;
    float pwm_timings[3] = {NAN, NAN, NAN};
    std::optional<float> i_bus;

    if (control_law_) {
        control_law_status = control_law_->get_output(
            output_timestamp, pwm_timings, &i_bus);
    }

    // 用控制律算出 PWM 占空比（[0,1]，按 TIM_1_8_PERIOD_CLOCKS 折算成 CCR 计数值）
    if (is_armed_ && control_law_status == ERROR_NONE) {
        uint16_t next_timings[] = {
            (uint16_t)(pwm_timings[0] * (float)TIM_1_8_PERIOD_CLOCKS),
            (uint16_t)(pwm_timings[1] * (float)TIM_1_8_PERIOD_CLOCKS),
            (uint16_t)(pwm_timings[2] * (float)TIM_1_8_PERIOD_CLOCKS)
        };
        if (control_law_ == &current_control_ && current_control_.motor_audio_loop_) {
            for (size_t phase = 0; phase < 3; ++phase) {
                next_timings[phase] = current_control_.motor_audio_loop_->quantize(
                    phase, pwm_timings[phase] * (float)TIM_1_8_PERIOD_CLOCKS, TIM_1_8_PERIOD_CLOCKS);
            }
        }
        apply_pwm_timings(next_timings, false);
    } else if (is_armed_) {
        if (!(timer_->Instance->BDTR & TIM_BDTR_MOE) && (control_law_status == ERROR_CONTROLLER_INITIALIZING)) {
            // 软件已 arm、硬件 MOE 还没打开时，容忍“控制器初始化中”这个错误；
            // 此时功率级尚未真正输出，I_bus 按 0 处理。
            i_bus = 0.0f;
        } else {
            disarm_with_error(control_law_status);
        }
    }

    if (!is_armed_) {
        // 上面任何一步失败都会导致 disarm，此时把 I_bus 归零。
        i_bus = 0.0f;
    } else if (is_armed_ && !i_bus.has_value()) {
        // 已 arm 就必须知道 I_bus，否则无法保证母线电流安全
        disarm_with_error(ERROR_UNKNOWN_CURRENT_MEASUREMENT);
        i_bus = 0.0f;
    }

    I_bus_ = *i_bus;

    if (*i_bus < config_.I_bus_hard_min || *i_bus > config_.I_bus_hard_max) {
        disarm_with_error(ERROR_I_BUS_OUT_OF_RANGE);
    }

    update_brake_current();
}
