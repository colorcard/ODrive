#ifndef __OSCILLOSCOPE_HPP
#define __OSCILLOSCOPE_HPP

#include <autogen/interfaces.hpp>
#include <array>

// 示波器缓冲区大小；启用该功能时可调大（会占用更多 RAM）
#define OSCILLOSCOPE_SIZE 4096

class Oscilloscope : public ODriveIntf::OscilloscopeIntf {
public:
    // trigger_src 是触发信号来源，data_src 是被采样量的指针（二级指针，允许运行时切换）
    Oscilloscope(float* trigger_src, float trigger_threshold, float** data_src)
        : trigger_src_(trigger_src), trigger_threshold_(trigger_threshold), data_src_(data_src) {}

    // 上位机读取缓冲，越界返回 NaN
    float get_val(uint32_t index) override {
        return index < OSCILLOSCOPE_SIZE ? data_[index] : NAN;
    }

    void update();
    // Audio telemetry reuses the oscilloscope RAM when no ordinary source is wired.
    void begin_manual(int axis_number);
    void store_manual(int axis_number, const std::array<float, 6>& row);
    uint32_t manual_rows(int axis_number) const;

    const uint32_t size_ = OSCILLOSCOPE_SIZE;
    const float* trigger_src_;
    const float trigger_threshold_;
    float* const * data_src_;

    float data_[OSCILLOSCOPE_SIZE] = {0};
    size_t pos_ = 0;    // 当前写入位置
    bool ready_ = false;      // 已武装，等待上穿阈值
    bool capturing_ = false;  // 正在采样

private:
    int manual_axis_ = -1;
    uint32_t manual_rows_ = 0;
};

#endif // __OSCILLOSCOPE_HPP
