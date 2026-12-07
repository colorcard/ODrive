#include <cmath>
#include "odrive_main.h"
#include "utils.hpp"

// 硬符号函数：输入 0 按正号处理（返回 +1，而不是 0）
float sign_hard(float val) {
    return (std::signbit(val)) ? -1.0f : 1.0f;
}

// 符号            说明
// Ta, Tv and Td   梯形（AL）轨迹三个阶段的时长：加速、匀速、减速
// Xi and Vi       为当前规划修正过的初始位置和初速度
// Xf              目标位置
// s               轨迹方向（符号）
// Vmax, Amax, Dmax and jmax  运动学约束
// Ar, Dr and Vr   实际达到的加速度、减速度和巡航速度

bool TrapezoidalTrajectory::planTrapezoidal(float Xf, float Xi, float Vi,
                                            float Vmax, float Amax, float Dmax) {
    float dX = Xf - Xi;  // 需要移动的距离
    float stop_dist = (Vi * Vi) / (2.0f * Dmax); // 以当前速度刹停所需的最小距离
    float dXstop = std::copysign(stop_dist, Vi); // 带上方向的刹停位移
    float s = sign_hard(dX - dXstop); // 巡航速度的符号（没有巡航段时也用于确定方向）
    Ar_ = s * Amax;  // 最大加速度（带符号）
    Dr_ = -s * Dmax; // 最大减速度（带符号）
    Vr_ = s * Vmax;  // 最大速度（带符号）

    // 如果初速已经高于巡航速度，那这一段应该是减速而不是加速，
    // 即论文里的 “double deceleration move”
    if ((s * Vi) > (s * Vr_)) {
        Ar_ = -s * Amax;
    }

    // 加速到 Vr、再从 Vr 减速到 0 各自需要的时间
    Ta_ = (Vr_ - Vi) / Ar_;
    Td_ = -Vr_ / Dr_;

    // 把加速段和减速段的速度曲线积分，得到“达到巡航速度所需的最小位移”
    float dXmin = 0.5f*Ta_*(Vr_ + Vi) + 0.5f*Td_*Vr_;

    // 位移是否足够长到能跑到巡航速度？
    if (s*dX < s*dXmin) {
        // 短行程：三角速度曲线，没有匀速段，巡航速度要重新解出来
        Vr_ = s * std::sqrt(std::max((Dr_*SQ(Vi) + 2*Ar_*Dr_*dX) / (Dr_ - Ar_), 0.0f));
        Ta_ = std::max(0.0f, (Vr_ - Vi) / Ar_);
        Td_ = std::max(0.0f, -Vr_ / Dr_);
        Tv_ = 0.0f;
    } else {
        // 长行程：梯形速度曲线，剩下的位移按巡航速度匀速走完
        Tv_ = (dX - dXmin) / Vr_;
    }

    // 补齐 eval() 逐周期采样时要用的常量
    Tf_ = Ta_ + Tv_ + Td_;
    Xi_ = Xi;
    Xf_ = Xf;
    Vi_ = Vi;
    yAccel_ = Xi + Vi*Ta_ + 0.5f*Ar_*SQ(Ta_); // 加速段结束时的位置

    return true;
}

// 按时间 t 采样轨迹：返回该时刻的位置 Y、速度 Yd、加速度 Ydd。
// 各分支对应三段规划：t<0 保持初始条件，Ta_ 之前加速，Ta_+Tv_ 之前匀速，
// Tf_ 之前减速，之后停在目标位置。
TrapezoidalTrajectory::Step_t TrapezoidalTrajectory::eval(float t) {
    Step_t trajStep;
    if (t < 0.0f) {  // 初始条件
        trajStep.Y   = Xi_;
        trajStep.Yd  = Vi_;
        trajStep.Ydd = 0.0f;
    } else if (t < Ta_) {  // 加速段
        trajStep.Y   = Xi_ + Vi_*t + 0.5f*Ar_*SQ(t);
        trajStep.Yd  = Vi_ + Ar_*t;
        trajStep.Ydd = Ar_;
    } else if (t < Ta_ + Tv_) {  // 匀速段
        trajStep.Y   = yAccel_ + Vr_*(t - Ta_);
        trajStep.Yd  = Vr_;
        trajStep.Ydd = 0.0f;
    } else if (t < Tf_) {  // 减速段
        float td     = t - Tf_;
        trajStep.Y   = Xf_ + 0.5f*Dr_*SQ(td);
        trajStep.Yd  = Dr_*td;
        trajStep.Ydd = Dr_;
    } else if (t >= Tf_) {  // 终止条件
        trajStep.Y   = Xf_;
        trajStep.Yd  = 0.0f;
        trajStep.Ydd = 0.0f;
    } else {
        // TODO: 理论上不可达（NaN 等），这里应该报错
    }

    return trajStep;
}