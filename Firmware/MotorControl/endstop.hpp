#ifndef __ENDSTOP_HPP
#define __ENDSTOP_HPP

#include "timer.hpp"
class Endstop {
   public:
    struct Config_t {
        float offset = 0;  // 回零时加在触发位置上的偏移 [turn]，用于补偿开关的动作距离
        uint32_t debounce_ms = 50;  // 去抖时间 [ms]，避免机械触点抖动被当成多次触发
        uint16_t gpio_num = 0;
        bool enabled = false;
        bool is_active_high = false;  // true 表示高电平有效；否则低电平有效（常见 NPN/光耦输出）

        // 自定义 setter：任一配置变化都重新应用（重置并重启去抖定时器）
        Endstop* parent = nullptr;
        void set_gpio_num(uint16_t value) { gpio_num = value; parent->apply_config(); }
        void set_enabled(uint32_t value) { enabled = value; parent->apply_config(); }
        void set_debounce_ms(uint32_t value) { debounce_ms = value; parent->apply_config(); }
    };


    Endstop::Config_t config_;
    Axis* axis_ = nullptr;

    bool apply_config();

    void update();
    constexpr bool get_state(){
        return endstop_state_;
    }

    // 上一周期未触发、本周期触发 → 上升沿（axis 状态机用它跳转）
    constexpr bool rose(){
        return (endstop_state_ != last_state_) && endstop_state_;
    }

    // 上一周期触发、本周期松开 → 下降沿
    constexpr bool fell(){
        return (endstop_state_ != last_state_) && !endstop_state_;
    }

    bool endstop_state_ = false;  // 去抖并做过极性归一后的逻辑状态

   private:
    bool last_state_ = false;
    bool pin_state_ = false;
    float pos_when_pressed_ = 0.0f;  // 预留：触发瞬间的位置（当前代码未使用）
    Timer<float> debounceTimer_;
};
#endif