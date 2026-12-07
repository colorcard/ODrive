
#include <utils.hpp>
#include <board.h>


// 由 alpha-beta 分量计算三相桥臂的上升沿时刻（归一化到 0.0–1.0），
// 采用幅值不变的 Clarke 变换，因此 alpha-beta 矢量的模不应大于 sqrt(3)/2。
// 成功返回 true；输入超出范围（无法用 SVM 合成）时返回 false。
std::tuple<float, float, float, bool> SVM(float alpha, float beta) {
    float tA, tB, tC;
    int Sextant;

    if (beta >= 0.0f) {
        if (alpha >= 0.0f) {
            //第一象限
            if (one_by_sqrt3 * beta > alpha)
                Sextant = 2; //扇区 v2-v3
            else
                Sextant = 1; //扇区 v1-v2
        } else {
            //第二象限
            if (-one_by_sqrt3 * beta > alpha)
                Sextant = 3; //扇区 v3-v4
            else
                Sextant = 2; //扇区 v2-v3
        }
    } else {
        if (alpha >= 0.0f) {
            //第四象限
            if (-one_by_sqrt3 * beta > alpha)
                Sextant = 5; //扇区 v5-v6
            else
                Sextant = 6; //扇区 v6-v1
        } else {
            //第三象限
            if (one_by_sqrt3 * beta > alpha)
                Sextant = 4; //扇区 v4-v5
            else
                Sextant = 5; //扇区 v5-v6
        }
    }

    switch (Sextant) {
        // 扇区 v1-v2
        case 1: {
            // 两个基本矢量的作用时间
            float t1 = alpha - one_by_sqrt3 * beta;
            float t2 = two_by_sqrt3 * beta;

            // 换算成三相 PWM 的占空比时刻
            tA = (1.0f - t1 - t2) * 0.5f;
            tB = tA + t1;
            tC = tB + t2;
        } break;

        // 扇区 v2-v3
        case 2: {
            // 两个基本矢量的作用时间
            float t2 = alpha + one_by_sqrt3 * beta;
            float t3 = -alpha + one_by_sqrt3 * beta;

            // 换算成三相 PWM 的占空比时刻
            tB = (1.0f - t2 - t3) * 0.5f;
            tA = tB + t3;
            tC = tA + t2;
        } break;

        // 扇区 v3-v4
        case 3: {
            // 两个基本矢量的作用时间
            float t3 = two_by_sqrt3 * beta;
            float t4 = -alpha - one_by_sqrt3 * beta;

            // 换算成三相 PWM 的占空比时刻
            tB = (1.0f - t3 - t4) * 0.5f;
            tC = tB + t3;
            tA = tC + t4;
        } break;

        // 扇区 v4-v5
        case 4: {
            // 两个基本矢量的作用时间
            float t4 = -alpha + one_by_sqrt3 * beta;
            float t5 = -two_by_sqrt3 * beta;

            // 换算成三相 PWM 的占空比时刻
            tC = (1.0f - t4 - t5) * 0.5f;
            tB = tC + t5;
            tA = tB + t4;
        } break;

        // 扇区 v5-v6
        case 5: {
            // 两个基本矢量的作用时间
            float t5 = -alpha - one_by_sqrt3 * beta;
            float t6 = alpha - one_by_sqrt3 * beta;

            // 换算成三相 PWM 的占空比时刻
            tC = (1.0f - t5 - t6) * 0.5f;
            tA = tC + t5;
            tB = tA + t6;
        } break;

        // 扇区 v6-v1
        case 6: {
            // 两个基本矢量的作用时间
            float t6 = -two_by_sqrt3 * beta;
            float t1 = alpha + one_by_sqrt3 * beta;

            // 换算成三相 PWM 的占空比时刻
            tA = (1.0f - t6 - t1) * 0.5f;
            tC = tA + t1;
            tB = tC + t6;
        } break;
    }

    // 三相都落在 [0,1] 才说明矢量可以被合成；否则是过调制，调用方应做电压限幅
    bool result_valid =
            tA >= 0.0f && tA <= 1.0f
         && tB >= 0.0f && tB <= 1.0f
         && tC >= 0.0f && tC <= 1.0f;
    return {tA, tB, tC, result_valid};
}

// 参考 https://math.stackexchange.com/a/1105038/81278
float fast_atan2(float y, float x) {
    // a := min (|x|, |y|) / max (|x|, |y|)，即较小分量夹角的正切值，范围 0..1
    float abs_y = std::abs(y);
    float abs_x = std::abs(x);
    // 分母加 FLT_MIN，避免 0/0 时除零
    float a = std::min(abs_x, abs_y) / (std::max(abs_x, abs_y) + std::numeric_limits<float>::min());
    // s := a * a
    float s = a * a;
    // r := ((-0.0464964749 * s + 0.15931422) * s - 0.327622764) * s * a + a
    float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    // |y| > |x| 时用 π/2 取补角
    if (abs_y > abs_x)
        r = 1.57079637f - r;
    // x < 0 时用 π 取补角
    if (x < 0.0f)
        r = 3.14159274f - r;
    // y < 0 时取反，得到 (-π, π] 的完整范围
    if (y < 0.0f)
        r = -r;

    return r;
}

// @brief: 返回距离 deadline 还有多少时间。
// 如果 deadline 已经过去则返回 0（除非过去得太久，见下面的符号位判断）
uint32_t deadline_to_timeout(uint32_t deadline_ms) {
    uint32_t now_ms = (uint32_t)((1000ull * (uint64_t)osKernelSysTick()) / osKernelSysTickFrequency);
    uint32_t timeout_ms = deadline_ms - now_ms;
    return (timeout_ms & 0x80000000) ? 0 : timeout_ms;
}

// @brief: 以当前时间为基准，把相对超时换算成绝对 deadline。
uint32_t timeout_to_deadline(uint32_t timeout_ms) {
    uint32_t now_ms = (uint32_t)((1000ull * (uint64_t)osKernelSysTick()) / osKernelSysTickFrequency);
    return now_ms + timeout_ms;
}

// @brief: 指定的系统时间（ms）在未来时返回非零值，否则返回 0。
// 如果该时间已经过去很久，受无符号回绕影响可能误判为非零。
int is_in_the_future(uint32_t time_ms) {
    return deadline_to_timeout(time_ms);
}

// @brief: 返回系统启动以来的微秒数
// 组合 HAL 的毫秒 tick 和定时器计数，读两次 tick 保证跨越进位时数值一致
uint32_t micros(void) {
    register uint32_t ms, cycle_cnt;
    do {
        ms = HAL_GetTick();
        cycle_cnt = TIM_TIME_BASE->CNT;
     } while (ms != HAL_GetTick());

    return (ms * 1000) + cycle_cnt;
}

// @brief: 忙等指定微秒数（us）
void delay_us(uint32_t us)
{
    uint32_t start = micros();
    while (micros() - start < (uint32_t) us) {
        asm volatile ("nop");
    }
}

