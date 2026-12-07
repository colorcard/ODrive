#ifndef __MECHANICAL_BRAKE_HPP
#define __MECHANICAL_BRAKE_HPP

#include <autogen/interfaces.hpp>

class MechanicalBrake : public ODriveIntf::MechanicalBrakeIntf  {
   public:
    struct Config_t {
        uint16_t gpio_num = 0;
        bool is_active_low = true;  // true：低电平吸合（常见继电器/抱闸模块）

        // 自定义 setter
        MechanicalBrake* parent = nullptr;
        void set_gpio_num(uint16_t value) { gpio_num = value; }
    };

    MechanicalBrake() {}

    MechanicalBrake::Config_t config_;
    Axis* axis_ = nullptr;

    // 由轴状态机在 IDLE 时调用 engage、电机上使能时调用 release
    void release();
    void engage();
};
#endif // __MECHANICAL_BRAKE_HPP