#ifndef __PWM_INPUT_HPP
#define __PWM_INPUT_HPP

#include <tim.h>
#include <array>

class PwmInput {
public:
    // htim 是负责输入捕获的定时器句柄，gpios 是四个通道对应的引脚（用于读取电平判断极性）
    PwmInput(TIM_HandleTypeDef* htim, std::array<uint16_t, 4> gpios)
            : htim_(htim), gpios_(gpios) {}

    void init();
    void on_capture();

private:
    // 单个通道的捕获处理，timestamp 来自对应 CCR
    void on_capture(int channel, uint32_t timestamp);

    TIM_HandleTypeDef* htim_;
    std::array<uint16_t, 4> gpios_;
};

#endif // __PWM_INPUT_HPP