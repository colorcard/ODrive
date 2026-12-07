#include <odrive_main.h>

// 轴回到 IDLE 状态（run_idle_loop）时抱闸，防止电机失能后负载滑落。
// 只有该 GPIO 确实被配置成 MECH_BRAKE 时才驱动，
// 避免把别的功能引脚（如 brake resistor、UART 等）误拉电平
void MechanicalBrake::engage() {
	if (odrv.config_.gpio_modes[config_.gpio_num] == ODriveIntf::GPIO_MODE_MECH_BRAKE){
		get_gpio(config_.gpio_num).write(config_.is_active_low ? 0 : 1);
	}
}

// 电机上使能（Motor::arm）时松闸；同样先确认 GPIO 用途，再按 is_active_low 输出相反电平
void MechanicalBrake::release() {
	if (odrv.config_.gpio_modes[config_.gpio_num] == ODriveIntf::GPIO_MODE_MECH_BRAKE){
		get_gpio(config_.gpio_num).write(config_.is_active_low ? 1 : 0);
	}
}
