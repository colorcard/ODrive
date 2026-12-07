#include <odrive_main.h>


// 由主控制循环每个周期调用一次：采样 GPIO，做去抖后更新逻辑状态
void Endstop::update() {
    debounceTimer_.update();
    last_state_ = endstop_state_;
    if (config_.enabled) {
        bool last_pin_state = pin_state_;

        pin_state_ = get_gpio(config_.gpio_num).read();

        // 引脚电平一变就重新计时，只有稳定超过 debounce_ms 才认为状态真的变了
        if (pin_state_ != last_pin_state)
            debounceTimer_.reset();

        if (debounceTimer_.expired())
            endstop_state_ = config_.is_active_high ? pin_state_ : !pin_state_;  // endstop_state_ 是归一化后的逻辑状态
    } else {
        endstop_state_ = false;
    }
}

// 配置变更后重新应用：重置去抖定时器并设置新的计步增量（按毫秒换算）
bool Endstop::apply_config() {
    debounceTimer_.reset();
    if (config_.enabled) {
        debounceTimer_.start();
    } else {
        debounceTimer_.stop();
    }
    debounceTimer_.setIncrement(config_.debounce_ms * 0.001f);
    return true;
}
