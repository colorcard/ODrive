#ifndef _TRAP_TRAJ_H
#define _TRAP_TRAJ_H

class TrapezoidalTrajectory {
public:
    struct Config_t {
        float vel_limit = 2.0f;   // [turn/s] 巡航速度上限
        float accel_limit = 0.5f; // [turn/s^2] 加速段加速度上限
        float decel_limit = 0.5f; // [turn/s^2] 减速段减速度上限
    };
    
    // 轨迹采样点：Y 位置 [turn]，Yd 速度 [turn/s]，Ydd 加速度 [turn/s^2]
    struct Step_t {
        float Y;
        float Yd;
        float Ydd;
    };

    // 规划一段“加速-匀速-减速”轨迹，把分段时长和常量写入成员，供 eval() 使用
    bool planTrapezoidal(float Xf, float Xi, float Vi,
                         float Vmax, float Amax, float Dmax);
    // 取 t 时刻的轨迹点（t 由控制器每个周期累加 current_meas_period）
    Step_t eval(float t);

    Axis* axis_ = nullptr;  // 由 Axis 构造函数回填
    Config_t config_;

    float Xi_;
    float Xf_;
    float Vi_;

    float Ar_;
    float Vr_;
    float Dr_;

    float Ta_;  // 加速段时长
    float Tv_;  // 匀速段时长
    float Td_;  // 减速段时长
    float Tf_;  // 总时长

    float yAccel_;  // 加速段结束时的位置

    float t_;  // 轨迹已经执行的时间
};

#endif