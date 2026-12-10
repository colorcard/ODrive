#pragma once

// Minimal board declarations to compile the production FOC and SVM on the host.
#include "autogen/interfaces.hpp"
#include "MotorControl/utils.hpp"

using Motor = ODriveIntf::MotorIntf;

#define CRITICAL_SECTION() if (true)
constexpr uint32_t TIM_1_8_CLOCK_HZ = 168000000;
constexpr int MAX_CONTROL_LOOP_UPDATE_TO_CURRENT_UPDATE_DELTA = 1878;
constexpr float current_meas_period = 0.000125f;
constexpr uint32_t osKernelSysTickFrequency = 1000;
inline uint32_t osKernelSysTick() { return 0; }
inline uint32_t HAL_GetTick() { return 0; }
inline struct { uint32_t CNT = 0; } host_timer;
#define TIM_TIME_BASE (&host_timer)
