#ifndef __TASK_TIMER_HPP
#define __TASK_TIMER_HPP

#include <stdint.h>
#include <board.h>

// 以下四个宏分别控制 TaskTimer 是否记录 起始时刻 / 结束时刻 / 单次时长 / 最大时长。
// 每打开一个，实时路径上就多一次 RAM 写入；它们的值是空的，只用于 #ifdef 判断。
#define MEASURE_START_TIME
#define MEASURE_END_TIME
#define MEASURE_LENGTH
#define MEASURE_MAX_LENGTH

inline uint16_t sample_TIM13() {
    constexpr uint16_t clocks_per_cnt = (uint16_t)((float)TIM_1_8_CLOCK_HZ / (float)TIM_APB1_CLOCK_HZ);
    return clocks_per_cnt * TIM13->CNT;  // TODO: 应改用 hw_config 里的定义
}

struct TaskTimer {
    uint32_t start_time_ = 0;
    uint32_t end_time_ = 0;
    uint32_t length_ = 0;
    uint32_t max_length_ = 0;

    static bool enabled; // 总开关：关闭时只统计 max_length_，不保存单次明细

    uint32_t start() {
        return sample_TIM13();
    }

    void stop(uint32_t start_time) {
        uint32_t end_time = sample_TIM13();
        uint32_t length = end_time - start_time;

        if (enabled) {
#ifdef MEASURE_START_TIME
            start_time_ = start_time;
#endif
#ifdef MEASURE_END_TIME
            end_time_ = end_time;
#endif
#ifdef MEASURE_LENGTH
            length_ = length;
#endif
        }
#ifdef MEASURE_MAX_LENGTH
        max_length_ = std::max(max_length_, length);
#endif
    }
};

// RAII 计时上下文：构造时记录起始时刻，析构时计算并写入本段代码的耗时。
// 这样即使在被测代码里提前 return/break 也能正确结束计时。
struct TaskTimerContext {
    TaskTimerContext(const TaskTimerContext&) = delete;
    TaskTimerContext(const TaskTimerContext&&) = delete;
    void operator=(const TaskTimerContext&) = delete;
    void operator=(const TaskTimerContext&&) = delete;
    TaskTimerContext(TaskTimer& timer) : timer_(timer), start_time(timer.start()) {}
    ~TaskTimerContext() { timer_.stop(start_time); }
    
    TaskTimer& timer_;
    uint32_t start_time;
    bool exit_ = false;
};

// MEASURE_TIME(timer) 后面紧跟一个语句块，用 for 循环制造一个作用域：
// 进入时构造 TaskTimerContext 记录起始时刻，离开作用域（含 break）时析构并统计耗时。
// 用 at most 一次迭代的 for 循环实现，是为了让被测代码块能直接写花括号，且不影响控制流。
#define MEASURE_TIME(timer) for (TaskTimerContext __task_timer_ctx{timer}; !__task_timer_ctx.exit_; __task_timer_ctx.exit_ = true)

#endif // __TASK_TIMER_HPP