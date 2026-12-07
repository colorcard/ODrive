
#include "oscilloscope.hpp"

// 示波器缓冲区大小；启用该功能时可调大（会占用更多 RAM）
#define OSCILLOSCOPE_SIZE 4096

// 由控制循环每周期调用：先等待触发（下穿阈值后再上穿），然后连续采样并存入环形缓冲
void Oscilloscope::update() {
    float trigger_data = trigger_src_ ? *trigger_src_ : 0.0f;
    float trigger_threshold = trigger_threshold_;
    float sample_data = data_src_ ? **data_src_ : 0.0f;

    // 信号低于阈值时武装（armed），之后的上穿才真正触发，等价于上升沿触发
    if (trigger_data < trigger_threshold) {
        ready_ = true;
    }
    if (ready_ && trigger_data >= trigger_threshold) {
        capturing_ = true;
        ready_ = false;
    }
    // 采集满 OSCILLOSCOPE_SIZE 个点后停止，等待上位机读取
    if (capturing_) {
        if (pos_ < OSCILLOSCOPE_SIZE) {
            data_[pos_++] = sample_data;
        } else {
            pos_ = 0;
            capturing_ = false;
        }
    }
}
