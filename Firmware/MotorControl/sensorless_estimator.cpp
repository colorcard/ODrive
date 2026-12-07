
#include "odrive_main.h"

void SensorlessEstimator::reset() {
    pll_pos_ = 0.0f;
    vel_estimate_ = 0.0f;
    V_alpha_beta_memory_[0] = 0.0f;
    V_alpha_beta_memory_[1] = 0.0f;
    flux_state_[0] = 0.0f;
    flux_state_[1] = 0.0f;
}

bool SensorlessEstimator::update() {
    // 算法来自论文：Sensorless Control of Surface-Mount Permanent-Magnet Synchronous Motors Based on a Nonlinear Observer
    // http://cas.ensmp.fr/~praly/Telechargement/Journaux/2010-IEEE_TPEL-Lee-Hong-Nam-Ortega-Praly-Astolfi.pdf
    // 具体对应式 8（以及式 4 和式 6）。

    // 与本周期电流采样对应的 V_alpha_beta，其实是两个控制周期之前算出的值。
    // 为了拿到正确的对应关系，它被保存了两份：一份是电流控制上报的
    // final_v_alpha/final_v_beta，另一份是这里的 V_alpha_beta_memory。

    // PLL：从观测到的磁链矢量中提取相位与速度
    // TODO: 这段 PLL 与编码器里的 PLL 有重复代码
    // 由带宽换算 PLL 增益
    float pll_kp = 2.0f * config_.pll_bandwidth;
    // 临界阻尼
    float pll_ki = 0.25f * (pll_kp * pll_kp);

    // 检查离散化近似是否稳定（要求 kp*T < 1）
    if (!(current_meas_period * pll_kp < 1.0f)) {
        error_ |= ERROR_UNSTABLE_GAIN;
        axis_->error_ |= Axis::ERROR_SENSORLESS_ESTIMATOR_FAILED;
        reset(); // 复位状态，等待下一次有效电流采样
        return false;
    }

    // TODO: 这里读取的值会被更高优先级中断修改，不是线程安全的。
    auto current_meas = axis_->motor_.current_meas_;
    if (!axis_->motor_.is_armed_) {
        // 电机未使能时电流无法测量，按 0 处理
        current_meas = {0.0f, 0.0f};
    }
    if (!current_meas.has_value()) {
        error_ |= ERROR_UNKNOWN_CURRENT_MEASUREMENT;
        axis_->error_ |= Axis::ERROR_SENSORLESS_ESTIMATOR_FAILED;
        reset(); // 复位状态，等待下一次有效电流采样
        return false;
    }

    // Clarke 变换：三相电流 → α/β
    float I_alpha_beta[2] = {
        current_meas->phA,
        one_by_sqrt3 * (current_meas->phB - current_meas->phC)};

    // α/β 轴磁链预测与观测
    float eta[2];
    for (int i = 0; i <= 1; ++i) {
        // y 是驱动磁链变化的总电压（论文式 4）
        float y = -axis_->motor_.config_.phase_resistance * I_alpha_beta[i] + V_alpha_beta_memory_[i];
        // 磁链动态：纯积分预测
        float x_dot = y;
        // 积分到当前时刻
        flux_state_[i] += x_dot * current_meas_period;

        // eta 是永磁体磁链估计（论文式 6）
        eta[i] = flux_state_[i] - axis_->motor_.config_.phase_inductance * I_alpha_beta[i];
    }

    // 非线性观测器修正（论文式 8）：
    float pm_flux_sqr = config_.pm_flux_linkage * config_.pm_flux_linkage;
    float est_pm_flux_sqr = eta[0] * eta[0] + eta[1] * eta[1];
    float bandwidth_factor = 1.0f / pm_flux_sqr;
    float eta_factor = 0.5f * (config_.observer_gain * bandwidth_factor) * (pm_flux_sqr - est_pm_flux_sqr);

    // α/β 轴向量运算
    for (int i = 0; i <= 1; ++i) {
        // 把观测器修正项加到磁链状态
        float x_dot = eta_factor * eta[i];
        // 换算到离散时间
        flux_state_[i] += x_dot * current_meas_period;
        // 重新计算 eta
        eta[i] = flux_state_[i] - axis_->motor_.config_.phase_inductance * I_alpha_beta[i];
    }

    // 磁链状态更新完毕，保存本周期电压供下一周期使用
    V_alpha_beta_memory_[0] = axis_->motor_.current_control_.final_v_alpha_;
    V_alpha_beta_memory_[1] = axis_->motor_.current_control_.final_v_beta_;

    float phase_vel = phase_vel_.previous().value_or(0.0f);

    // 先用速度外推 PLL 相位
    pll_pos_ = wrap_pm_pi(pll_pos_ + current_meas_period * phase_vel);
    // 用观测到的永磁体相位修正 PLL 相位
    float phase = fast_atan2(eta[1], eta[0]);
    float delta_phase = wrap_pm_pi(phase - pll_pos_);
    pll_pos_ = wrap_pm_pi(pll_pos_ + current_meas_period * pll_kp * delta_phase);
    // 用鉴相结果修正 PLL 速度
    phase_vel += current_meas_period * pll_ki * delta_phase;

    // 输出：相位直接取观测器的 atan2 结果，速度取 PLL 估计
    phase_ = phase;
    phase_vel_ = phase_vel;
    vel_estimate_ = phase_vel / (std::max((float)axis_->motor_.config_.pole_pairs, 1.0f) * 2.0f * M_PI);

    return true;
};
