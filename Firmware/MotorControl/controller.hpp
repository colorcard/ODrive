#ifndef __CONTROLLER_HPP
#define __CONTROLLER_HPP

class Controller : public ODriveIntf::ControllerIntf {
public:
    struct Anticogging_t {
        uint32_t index = 0;
        float cogging_map[3600];  // 齿槽补偿表：一圈 3600 点，存维持各位置所需的转矩
        bool pre_calibrated = false;
        bool calib_anticogging = false;  // 置位后控制环逐个位置点采样标定
        float calib_pos_threshold = 1.0f;
        float calib_vel_threshold = 1.0f;
        float cogging_ratio = 1.0f;
        bool anticogging_enabled = true;
    };

    struct Autotuning_t {  // TUNING 输入模式下注入的正弦幅值
        float frequency = 0.0f;
        float pos_amplitude = 0.0f;
        float vel_amplitude = 0.0f;
        float torque_amplitude = 0.0f;
    };

    // 控制律参数（单位约定）：
    //   pos_gain             [(turn/s)/turn]      位置误差 -> 速度给定
    //   vel_gain             [N·m/(turn/s)]       速度误差 -> 转矩
    //   vel_integrator_gain  [N·m/(turn/s·s)]     速度误差积分 -> 转矩
    //   vel_limit            [turn/s]             速度给定/超速保护阈值
    //   vel_ramp_rate        [(turn/s)/s]         VEL_RAMP 模式的速度斜率
    //   inertia              [N·m/(turn/s^2)]     加速度前馈
    struct Config_t {
        ControlMode control_mode = CONTROL_MODE_POSITION_CONTROL;  // 见 ControlMode_t
        InputMode input_mode = INPUT_MODE_PASSTHROUGH;             // 见 InputMode_t
        float pos_gain = 20.0f;                  // [(turn/s) / turn] 位置环增益：位置误差 → 速度给定
        float vel_gain = 1.0f / 6.0f;            // [Nm/(turn/s)] 速度环比例增益
        // float vel_gain = 0.2f / 200.0f,       // [Nm/(rad/s)] <sensorless example>
        float vel_integrator_gain = 2.0f / 6.0f; // [Nm/(turn/s * s)] 速度环积分增益
        float vel_limit = 2.0f;                  // [turn/s] 速度给定上限，Infinity 表示不限
        float vel_limit_tolerance = 1.2f;        // 相对 vel_limit 的倍数，超过即报 OVERSPEED；Infinity 关闭
        float vel_integrator_limit = INFINITY;   // 速度积分器输出限幅，Infinity 表示不限
        float vel_ramp_rate = 1.0f;              // [(turn/s) / s] VEL_RAMP 模式下速度给定的最大变化率
        float torque_ramp_rate = 0.01f;          // [Nm/s] TORQUE_RAMP 模式下转矩给定的最大变化率
        bool circular_setpoints = false;         // 循环位置模式（转台等可无限旋转的场合）
        float circular_setpoint_range = 1.0f;    // circular_setpoints 为 true 时的循环范围 [turn]
        uint32_t steps_per_circular_range = 1024; // 一个循环范围对应的 STEP/DIR 步数
        float inertia = 0.0f;                    // [Nm/(turn/s^2)] 转动惯量，把加速度前馈换算成转矩
        float input_filter_bandwidth = 2.0f;     // [1/s] POS_FILTER 输入滤波带宽
        float homing_speed = 0.25f;              // [turn/s] 回零速度
        Anticogging_t anticogging;
        float gain_scheduling_width = 10.0f;     // 增益调度宽度：位置误差小于该值时线性降低速度环增益
        bool enable_gain_scheduling = false;
        bool enable_vel_limit = true;
        bool enable_overspeed_error = true;
        bool enable_torque_mode_vel_limit = true;  // 电流（转矩）模式下也启用速度限制（需要有效的速度估计）
        uint8_t axis_to_mirror = -1;             // MIRROR 模式跟随的轴号
        float mirror_ratio = 1.0f;               // MIRROR 模式位置/速度缩放系数
        float torque_mirror_ratio = 0.0f;        // MIRROR 模式转矩缩放系数，默认 0 表示不镜像转矩
        uint8_t load_encoder_axis = -1;  // 负载编码器所在轴号；默认由轴号决定，在 load_configuration() 里设置。设为 -1 表示改用无感估计器。
        float mechanical_power_bandwidth = 20.0f; // [rad/s] 机械功率低通截止频率，用于 spinout 检测
        float electrical_power_bandwidth = 20.0f; // [rad/s] 电功率低通截止频率，用于 spinout 检测
        float spinout_electrical_power_threshold = 10.0f; // [W] spinout 检测的电功率阈值
        float spinout_mechanical_power_threshold = -10.0f; // [W] spinout 检测的机械功率阈值

        // 自定义 setter：写配置时顺带触发重算或重新应用
        Controller* parent;
        void set_input_filter_bandwidth(float value) { input_filter_bandwidth = value; parent->update_filter_gains(); }
        void set_steps_per_circular_range(uint32_t value) { steps_per_circular_range = value > 0 ? value : steps_per_circular_range; }
        void set_control_mode(ControlMode value) { control_mode = value; parent->control_mode_updated(); }
    };

    
    bool apply_config();

    void reset();
    void set_error(Error error);

    constexpr void input_pos_updated() {
        input_pos_updated_ = true;
    }
    // 控制模式变更后调用：进入位置类模式时用当前估计位置初始化 setpoint，避免位置跳变
    bool control_mode_updated();
    void set_input_pos_and_steps(float pos);

    // 选择反馈编码器（目前只有声明，controller.cpp 中没有对应实现）
    bool select_encoder(size_t encoder_num);

    // 梯形轨迹模式（INPUT_MODE_TRAP_TRAJ）相关接口
    void move_to_pos(float goal_point);
    void move_incremental(float displacement, bool from_goal_point);
    
    // TODO: 让这里的标定流程风格和其他标定循环保持一致
    void start_anticogging_calibration();
    float remove_anticogging_bias();
    bool anticogging_calibration(float pos_estimate, float vel_estimate);
    
    float get_anticogging_value(uint32_t index) {
        return (index < 3600) ? config_.anticogging.cogging_map[index] : 0.0f;
    }

    void update_filter_gains();
    // 每个控制周期调用一次，输入估计值 → 输出 torque_output_
    bool update();

    Config_t config_;
    Axis* axis_ = nullptr; // 由 Axis 构造函数回填

    Error error_ = ERROR_NONE;
    float last_error_time_ = 0.0f;

    // 输入端口：由 axis 连接；未连接时 present() 返回空，需要该值的分支会报 ERROR_INVALID_ESTIMATE
    InputPort<float> pos_estimate_linear_src_;
    InputPort<float> pos_estimate_circular_src_;
    InputPort<float> vel_estimate_src_;
    InputPort<float> pos_wrap_src_; 

    float pos_setpoint_ = 0.0f; // [turns] 位置给定，级联的起点
    float vel_setpoint_ = 0.0f; // [turn/s] 速度给定，位置环输出或直接来自输入
    // float vel_setpoint = 800.0f; <sensorless example>
    float vel_integrator_torque_ = 0.0f;    // [Nm] 速度积分器累计的转矩
    float torque_setpoint_ = 0.0f;  // [Nm] 各输入模式算出的转矩给定（随后会限幅到 Tlim）

    float input_pos_ = 0.0f;     // [turns] 上位机写入的位置指令
    float input_vel_ = 0.0f;     // [turn/s] 上位机写入的速度指令
    float input_torque_ = 0.0f;  // [Nm] 上位机写入的转矩指令
    float input_filter_kp_ = 0.0f;  // [1/s^2] POS_FILTER 位置误差增益
    float input_filter_ki_ = 0.0f;  // [1/s]   POS_FILTER 速度误差增益

    Autotuning_t autotuning_;       // TUNING 模式的正弦频率与幅值
    float autotuning_phase_ = 0.0f; // [rad] TUNING 正弦相位累加器
    
    bool input_pos_updated_ = false;  // 置位后在 TRAP_TRAJ 模式下触发一次重新规划
    
    bool trajectory_done_ = true;  // 没有有效轨迹时为 true，update() 会跳过轨迹采样

    bool anticogging_valid_ = false;
    float mechanical_power_ = 0.0f; // [W] 机械功率低通值
    float electrical_power_ = 0.0f; // [W] 电功率低通值

    // 输出：本周期算出的转矩给定，交给电机模块换算成 Iq 给定
    OutputPort<float> torque_output_ = 0.0f;

    // 自定义 setter：写 input_pos 时同步更新 STEP/DIR 步数并标记需要重新规划
    void set_input_pos(float value) { set_input_pos_and_steps(value); input_pos_updated(); }
};

#endif // __CONTROLLER_HPP
