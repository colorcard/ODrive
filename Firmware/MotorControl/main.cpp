
#define __MAIN_CPP__
#include "odrive_main.h"
#include "nvm_config.hpp"

#include "usart.h"
#include "freertos_vars.h"
#include "usb_device.h"
#include <communication/interface_usb.h>
#include <communication/interface_uart.h>
#include <communication/interface_i2c.h>
#include <communication/interface_can.hpp>

osSemaphoreId sem_usb_irq;
osMessageQId uart_event_queue;
osMessageQId usb_event_queue;
osSemaphoreId sem_can;

#if defined(STM32F405xx)
// 把 FreeRTOS 堆放进 CCM（core coupled memory）：CCM 只有 CPU 能访问、不参与 DMA，
// 这样堆访问不占用主 SRAM 的总线带宽，主 SRAM 可以完整留给 DMA 缓冲区。
__attribute__((section(".ccmram")))
#endif
uint8_t ucHeap[configTOTAL_HEAP_SIZE];

uint32_t _reboot_cookie __attribute__ ((section (".noinit")));
extern char _estack; // 由链接脚本提供：栈顶地址，跳转内置 bootloader 前要恢复到 MSP


ODrive odrv{};


ConfigManager config_manager;

class StatusLedController {
public:
    void update();
};

StatusLedController status_led_controller;

void StatusLedController::update() {
#if HW_VERSION_MAJOR == 4
    uint32_t t = HAL_GetTick();

    bool is_booting = std::any_of(axes.begin(), axes.end(), [](Axis& axis){
        return axis.current_state_ == Axis::AXIS_STATE_UNDEFINED;
    });

    if (is_booting) {
        return;
    }

    bool is_armed = std::any_of(axes.begin(), axes.end(), [](Axis& axis){
        return axis.motor_.is_armed_;
    });
    bool any_error = odrv.any_error();

    if (is_armed) {
        // 电机已使能（armed）：绿色快速脉冲；有错误时把红色分量抬到一半
        const uint32_t period_ms = 256;
        const uint8_t min_brightness = 0;
        const uint8_t max_brightness = 255;
        uint32_t brightness = std::abs((int32_t)(t % period_ms) - (int32_t)(period_ms / 2)) * (max_brightness - min_brightness) / (period_ms / 2) + min_brightness;
        brightness = (brightness * brightness) >> 8; // 人眼亮度感知近似 sqrt，先平方再做 gamma 近似
        status_led.set_color(rgb_t{(uint8_t)(any_error ? brightness / 2 : 0), (uint8_t)brightness, 0});
    } else if (any_error) {
        // 有错误：红色脉冲
        const uint32_t period_ms = 1024;
        const uint8_t min_brightness = 0;
        const uint8_t max_brightness = 255;
        uint32_t brightness = std::abs((int32_t)(t % period_ms) - (int32_t)(period_ms / 2)) * (max_brightness - min_brightness) / (period_ms / 2) + min_brightness;
        brightness = (brightness * brightness) >> 8; // 人眼亮度感知近似 sqrt，先平方再做 gamma 近似
        status_led.set_color(rgb_t{(uint8_t)brightness, 0, 0});
    } else {
        // 正常待机：蓝色慢速脉冲
        const uint32_t period_ms = 4096;
        const uint8_t min_brightness = 50;
        const uint8_t max_brightness = 160;
        uint32_t brightness = std::abs((int32_t)(t % period_ms) - (int32_t)(period_ms / 2)) * (max_brightness - min_brightness) / (period_ms / 2) + min_brightness;
        brightness = (brightness * brightness) >> 8; // 人眼亮度感知近似 sqrt，先平方再做 gamma 近似
        status_led.set_color(rgb_t{0, 0, (uint8_t)brightness});
    }
#endif
}

static bool config_read_all() {
    bool success = board_read_config() &&
           config_manager.read(&odrv.config_) &&
           config_manager.read(&odrv.can_.config_);
    for (size_t i = 0; (i < AXIS_COUNT) && success; ++i) {
        success = config_manager.read(&encoders[i].config_) &&
                  config_manager.read(&axes[i].sensorless_estimator_.config_) &&
                  config_manager.read(&axes[i].controller_.config_) &&
                  config_manager.read(&axes[i].trap_traj_.config_) &&
                  config_manager.read(&axes[i].min_endstop_.config_) &&
                  config_manager.read(&axes[i].max_endstop_.config_) &&
                  config_manager.read(&axes[i].mechanical_brake_.config_) &&
                  config_manager.read(&motors[i].config_) &&
                  config_manager.read(&motors[i].fet_thermistor_.config_) &&
                  config_manager.read(&motors[i].motor_thermistor_.config_) &&
                  config_manager.read(&axes[i].config_);
    }
    return success;
}

static bool config_write_all() {
    bool success = board_write_config() &&
           config_manager.write(&odrv.config_) &&
           config_manager.write(&odrv.can_.config_);
    for (size_t i = 0; (i < AXIS_COUNT) && success; ++i) {
        success = config_manager.write(&encoders[i].config_) &&
                  config_manager.write(&axes[i].sensorless_estimator_.config_) &&
                  config_manager.write(&axes[i].controller_.config_) &&
                  config_manager.write(&axes[i].trap_traj_.config_) &&
                  config_manager.write(&axes[i].min_endstop_.config_) &&
                  config_manager.write(&axes[i].max_endstop_.config_) &&
                  config_manager.write(&axes[i].mechanical_brake_.config_) &&
                  config_manager.write(&motors[i].config_) &&
                  config_manager.write(&motors[i].fet_thermistor_.config_) &&
                  config_manager.write(&motors[i].motor_thermistor_.config_) &&
                  config_manager.write(&axes[i].config_);
    }
    return success;
}

static void config_clear_all() {
    odrv.config_ = {};
    odrv.can_.config_ = {};
    for (size_t i = 0; i < AXIS_COUNT; ++i) {
        encoders[i].config_ = {};
        axes[i].sensorless_estimator_.config_ = {};
        axes[i].controller_.config_ = {};
        axes[i].controller_.config_.load_encoder_axis = i;
        axes[i].trap_traj_.config_ = {};
        axes[i].min_endstop_.config_ = {};
        axes[i].max_endstop_.config_ = {};
        axes[i].mechanical_brake_.config_ = {};
        motors[i].config_ = {};
        motors[i].fet_thermistor_.config_ = {};
        motors[i].motor_thermistor_.config_ = {};
        axes[i].clear_config();
    }
}

static bool config_apply_all() {
    bool success = odrv.can_.apply_config();
    for (size_t i = 0; (i < AXIS_COUNT) && success; ++i) {
        success = encoders[i].apply_config(motors[i].config_.motor_type)
               && axes[i].controller_.apply_config()
               && axes[i].min_endstop_.apply_config()
               && axes[i].max_endstop_.apply_config()
               && motors[i].apply_config()
               && motors[i].motor_thermistor_.apply_config()
               && axes[i].apply_config();
    }
    return success;
}

bool ODrive::save_configuration(void) {
    bool success;

    CRITICAL_SECTION() {
        bool any_armed = std::any_of(axes.begin(), axes.end(),
            [](auto& axis){ return axis.motor_.is_armed_; });
        if (any_armed) {
            return false;
        }

        size_t config_size = 0;
        success = config_manager.prepare_store()
               && config_write_all()
               && config_manager.start_store(&config_size)
               && config_write_all()
               && config_manager.finish_store();

        // FIXME: 擦写 Flash 时 CPU 会暂停，save_configuration 期间可能漏掉中断
        // （编码器更新、step/dir 脉冲），漏事件不可接受，所以这里直接重启，
        // 让重启后的状态与刚写入的配置一致。
        NVIC_SystemReset();
    }

    return success;
}

void ODrive::erase_configuration(void) {
    NVM_erase();

    // FIXME: 这次重启是权宜做法：NVM 已被擦除，但 RAM 里仍是旧配置，若不重启，
    // 下次 save_configuration 会把旧值又写回 NVM。正确做法是把 RAM 中的配置
    // 复位为默认值，但目前多处启动流程依赖配置，且在此处做重置会栈溢出。
    NVIC_SystemReset();
}

void ODrive::enter_dfu_mode() {
    if ((hw_version_major_ == 3) && (hw_version_minor_ >= 5)) {
        __asm volatile ("CPSID I\n\t":::"memory"); // 关中断，避免重启前还有中断改写状态
        _reboot_cookie = 0xDEADBEEF;
        NVIC_SystemReset();
    } else {
        /*
        * 只有板版本 >= 3.5 才允许进入 DFU：STM32 内置 DFU bootloader 会打开
        * PB10(AUX_H) 和 PB11(AUX_L) 的内部上拉，在老板上会让制动电阻 FET 直通烧毁。
        * 如果确实要在老板上使用，先给 AUX_L 和 AUX_H 加 3.3k 下拉电阻，
        * 然后才可以取消下面几行的注释。
        */
        //__asm volatile ("CPSID I\n\t":::"memory"); // disable interrupts
        //_reboot_cookie = 0xDEADFE75;
        //NVIC_SystemReset();
    }
}

bool ODrive::any_error() {
    return error_ != ODrive::ERROR_NONE
        || std::any_of(axes.begin(), axes.end(), [](Axis& axis){
            return axis.error_ != Axis::ERROR_NONE
                || axis.motor_.error_ != Motor::ERROR_NONE
                || axis.sensorless_estimator_.error_ != SensorlessEstimator::ERROR_NONE
                || axis.encoder_.error_ != Encoder::ERROR_NONE
                || axis.controller_.error_ != Controller::ERROR_NONE;
        });
}

uint64_t ODrive::get_drv_fault() {
#if AXIS_COUNT == 1
    return motors[0].gate_driver_.get_error();
#elif AXIS_COUNT == 2
    return (uint64_t)motors[0].gate_driver_.get_error() | ((uint64_t)motors[1].gate_driver_.get_error() << 32ULL);
#else
    #error "not supported"
#endif
}

void ODrive::clear_errors() {
    for (auto& axis: axes) {
        axis.motor_.error_ = Motor::ERROR_NONE;
        axis.controller_.error_ = Controller::ERROR_NONE;
        axis.sensorless_estimator_.error_ = SensorlessEstimator::ERROR_NONE;
        axis.encoder_.error_ = Encoder::ERROR_NONE;
        axis.encoder_.spi_error_rate_ = 0.0f;
        axis.error_ = Axis::ERROR_NONE;
    }
    error_ = ERROR_NONE;
    if (odrv.config_.enable_brake_resistor) {
        safety_critical_arm_brake_resistor();
    }
}

extern "C" {

void vApplicationStackOverflowHook(xTaskHandle *pxTask, signed portCHAR *pcTaskName) {
    for(auto& axis: axes){
        axis.motor_.disarm();
    }
    safety_critical_disarm_brake_resistor();
    for (;;); // TODO: 应执行明确的安全动作，而不是死循环
}

void vApplicationIdleHook(void) {
    if (odrv.system_stats_.fully_booted) {
        odrv.system_stats_.uptime = xTaskGetTickCount();
        odrv.system_stats_.min_heap_space = xPortGetMinimumEverFreeHeapSize();

        uint32_t min_stack_space[AXIS_COUNT];
        std::transform(axes.begin(), axes.end(), std::begin(min_stack_space), [](auto& axis) { return uxTaskGetStackHighWaterMark(axis.thread_id_) * sizeof(StackType_t); });
        odrv.system_stats_.max_stack_usage_axis = axes[0].stack_size_ - *std::min_element(std::begin(min_stack_space), std::end(min_stack_space));
        odrv.system_stats_.max_stack_usage_usb = stack_size_usb_thread - uxTaskGetStackHighWaterMark(usb_thread) * sizeof(StackType_t);
        odrv.system_stats_.max_stack_usage_uart = stack_size_uart_thread - uxTaskGetStackHighWaterMark(uart_thread) * sizeof(StackType_t);
        odrv.system_stats_.max_stack_usage_startup = stack_size_default_task - uxTaskGetStackHighWaterMark(defaultTaskHandle) * sizeof(StackType_t);
        odrv.system_stats_.max_stack_usage_can = odrv.can_.stack_size_ - uxTaskGetStackHighWaterMark(odrv.can_.thread_id_) * sizeof(StackType_t);
        odrv.system_stats_.max_stack_usage_analog =  stack_size_analog_thread - uxTaskGetStackHighWaterMark(analog_thread) * sizeof(StackType_t);

        odrv.system_stats_.stack_size_axis = axes[0].stack_size_;
        odrv.system_stats_.stack_size_usb = stack_size_usb_thread;
        odrv.system_stats_.stack_size_uart = stack_size_uart_thread;
        odrv.system_stats_.stack_size_startup = stack_size_default_task;
        odrv.system_stats_.stack_size_can = odrv.can_.stack_size_;
        odrv.system_stats_.stack_size_analog = stack_size_analog_thread;

        odrv.system_stats_.prio_axis = osThreadGetPriority(axes[0].thread_id_);
        odrv.system_stats_.prio_usb = osThreadGetPriority(usb_thread);
        odrv.system_stats_.prio_uart = osThreadGetPriority(uart_thread);
        odrv.system_stats_.prio_startup = osThreadGetPriority(defaultTaskHandle);
        odrv.system_stats_.prio_can = osThreadGetPriority(odrv.can_.thread_id_);
        odrv.system_stats_.prio_analog = osThreadGetPriority(analog_thread);

        status_led_controller.update();
    }
}
}

/**
 * @brief 执行对实时性要求最高的系统级检查。
 * 
 * 每次电流采样（每个电机）之后都会调用本函数，因此必须尽快返回：
 * 它运行在电流环中断上下文，耗时直接侵占下一个 PWM 周期的时间预算。
 */
void ODrive::do_fast_checks() {
    if (!(vbus_voltage >= config_.dc_bus_undervoltage_trip_level))
        disarm_with_error(ERROR_DC_BUS_UNDER_VOLTAGE);
    if (!(vbus_voltage <= config_.dc_bus_overvoltage_trip_level))
        disarm_with_error(ERROR_DC_BUS_OVER_VOLTAGE);
}

/**
 * @brief 让系统上所有功率级（所有电机和制动电阻）进入断开/浮空状态。
 *
 * 出现系统级异常、继续让功率流过系统整体上不安全时调用。
 */
void ODrive::disarm_with_error(Error error) {
    CRITICAL_SECTION() {
        for (auto& axis: axes) {
            axis.motor_.disarm_with_error(Motor::ERROR_SYSTEM_LEVEL);
        }
        safety_critical_disarm_brake_resistor();
        error_ |= error;
    }
}

/**
 * @brief 执行周期性采样任务。
 * 
 * 所有需要采集真实世界数据的组件都应在这里采样：本函数运行在最高优先级的
 * 硬件中断里，采样时刻与 PWM 周期严格对齐，时序抖动最小。
 * 
 * 从本函数调用的所有函数都应遵守以下规则：
 *  - 每次迭代尽量使用相同的 CPU 周期数。
 *    （原因：后面执行的采样任务同样需要最小的时序抖动）
 *  - 尽量少用周期。
 *    （原因：该中断会阻塞其他重要中断（TODO: 具体是哪些？））
 *  - 不要调用任何 FreeRTOS 函数。
 *    （原因：本中断优先级高于系统调用允许的最高优先级）
 * 
 * 耗时且时序不确定的逻辑/运算应放到 control_loop_cb() 里执行。
 */
void ODrive::sampling_cb() {
    n_evt_sampling_++;

    MEASURE_TIME(task_times_.sampling) {
        for (auto& axis: axes) {
            axis.encoder_.sample_now();
        }
    }
}

/**
 * @brief 执行周期性控制环，运行频率 8 kHz（与 PWM 载波同步）。
 * 
 * 本函数运行在较低优先级的中断上下文，因此允许调用 CMSIS 函数；
 * 但优先级仍高于通信类任务，保证控制环不会被 USB/UART 收发拖慢。
 * 
 * 同一周期内的执行顺序（后级只能消费前级本周期写入的 OutputPort 值）：
 * 复位 OutputPort -> endstop 更新 -> 错误/看门狗检查 -> 热敏/encoder 更新
 * -> sensorless/acim 估计 -> controller 位置速度环 -> motor 转矩到电流
 * -> current control -> 唤醒 axis 线程。
 * 
 * @param update_cnt: 更新事件的真实计数（16 位回绕）。即使偶尔漏掉定时器
 *        更新中断，也要能由它推算出正确的时间戳，所以该计数不能依赖任何中断。
 */
void ODrive::control_loop_cb(uint32_t timestamp) {
    last_update_timestamp_ = timestamp;
    n_evt_control_loop_++;

    // 本函数是 8 kHz 实时控制链的总调度器，执行顺序不能随意交换：
    //   1) 先把所有 OutputPort 标旧，保证本轮只消费本轮新写入的值；
    //   2) 先更新采样/估计（编码器、无感、ACIM），控制器才能拿到本拍反馈；
    //   3) 外环 Controller 先算转矩，Motor 再把转矩换成 Id/Iq，最后 FOC 用 Id/Iq 算电压；
    //   4) 所有轴都算完后才唤醒 axis 线程，避免状态机读到半更新的数据。
    // 单位约定：位置 turn，速度 turn/s，转矩 N·m，电流 A，电压 V，电角度 rad。

    // TODO: 下面大部分流程应改为由一个可配置的组件列表驱动

    MEASURE_TIME(task_times_.control_loop_misc) {
        // 先把所有 OutputPort 置为“过期”（age 递增），这样本轮消费端读到的值
        // 一定是本周期新写入的；读不到就说明生产者在本次迭代里没运行。
        // 若这里漏掉某个端口，最坏影响只是新鲜度检查失效。
        // TODO: 也许可以让 OutputPort 自身检测同一周期内的重复写入。
        for (auto& axis: axes) {
            axis.acim_estimator_.slip_vel_.reset();
            axis.acim_estimator_.stator_phase_vel_.reset();
            axis.acim_estimator_.stator_phase_.reset();
            axis.controller_.torque_output_.reset();
            axis.encoder_.phase_.reset();
            axis.encoder_.phase_vel_.reset();
            axis.encoder_.pos_estimate_.reset();
            axis.encoder_.vel_estimate_.reset();
            axis.encoder_.pos_circular_.reset();
            axis.motor_.Vdq_setpoint_.reset();
            axis.motor_.Idq_setpoint_.reset();
            axis.open_loop_controller_.Idq_setpoint_.reset();
            axis.open_loop_controller_.Vdq_setpoint_.reset();
            axis.open_loop_controller_.phase_.reset();
            axis.open_loop_controller_.phase_vel_.reset();
            axis.open_loop_controller_.total_distance_.reset();
            axis.sensorless_estimator_.phase_.reset();
            axis.sensorless_estimator_.phase_vel_.reset();
            axis.sensorless_estimator_.vel_estimate_.reset();
        }

        // 通信和示波器不属于控制律，放在最前面，避免拖慢后面的实时链。
        uart_poll();
        odrv.oscilloscope_.update();
    }

    // 限位状态参与错误检查和后续状态机决策，必须先于控制更新。
    for (auto& axis : axes) {
        MEASURE_TIME(axis.task_times_.endstop_update) {
            axis.min_endstop_.update();
            axis.max_endstop_.update();
        }
    }

    // 任一组件错误或看门狗超时都立即 disarm；disarm 后仍走完本拍，保证状态一致。
    MEASURE_TIME(task_times_.control_loop_checks) {
        for (auto& axis: axes) {
            // 在 axis 层及所有子组件中查找错误
            bool checks_ok = axis.do_checks(timestamp);

            // 确认看门狗被喂过；超时同样直接 disarm
            bool watchdog_ok = axis.watchdog_check();

            if (!checks_ok || !watchdog_ok) {
                axis.motor_.disarm();
            }
        }
    }

    // 所有轴的编码器必须先更新完：控制器可能通过 load_encoder_axis 读取另一轴的位置。
    for (auto& axis: axes) {
        // 子组件应通过 set_error 上报错误，错误会汇总到 axis 的 error_
        MEASURE_TIME(axis.task_times_.thermistor_update) {
            axis.motor_.fet_thermistor_.update();
            axis.motor_.motor_thermistor_.update();
        }

        MEASURE_TIME(axis.task_times_.encoder_update)
            axis.encoder_.update();
    }

    // 每个轴按“估计 → 外环 → 转矩/电流给定 → 电流环”的顺序执行；
    // 后级只消费前级本拍写入的 OutputPort，读不到新值就会报估计/给定错误。
    for (auto& axis: axes) {
        if (axis.current_state_ == Axis::AXIS_STATE_MOTOR_AUDIO) {
            const uint16_t audio_start = sample_TIM13();
            axis.motor_audio_.update();
            const uint16_t audio_end = sample_TIM13();
            const uint32_t audio_ticks = audio_end >= audio_start
                ? audio_end - audio_start : CONTROL_TIMER_PERIOD_TICKS - audio_start + audio_end;
            axis.motor_audio_.max_update_ticks_ =
                std::max(axis.motor_audio_.max_update_ticks_, audio_ticks);
            MEASURE_TIME(axis.task_times_.current_controller_update)
                axis.motor_.current_control_.update(timestamp);
            continue;
        }

        MEASURE_TIME(axis.task_times_.sensorless_estimator_update)
            axis.sensorless_estimator_.update();

        MEASURE_TIME(axis.task_times_.controller_update) {
            if (!axis.controller_.update()) { // 输入是 encoder 的位置/速度估计
                axis.error_ |= Axis::ERROR_CONTROLLER_FAILED;
            }
        }

        MEASURE_TIME(axis.task_times_.open_loop_controller_update)
            axis.open_loop_controller_.update(timestamp);

        MEASURE_TIME(axis.task_times_.motor_update)
            axis.motor_.update(timestamp); // 输入是 controller 的转矩给定和 encoder 的电角度速度

        MEASURE_TIME(axis.task_times_.current_controller_update)
            axis.motor_.current_control_.update(timestamp); // 给定来自 controller_ 或 open_loop_controller_，角度来自 encoder_/sensorless_estimator_/acim_estimator_
    }

    // 通知各 axis 线程：本轮控制环已完成，可以读取新数据了。
    // 状态机线程只做状态切换/校准，不参与 8 kHz 实时运算。
    for (auto& axis: axes) {
        if (axis.thread_id_) {
            osSignalSet(axis.thread_id_, 0x0001);
        }
    }

    get_gpio(odrv.config_.error_gpio_pin).write(odrv.any_error());
}


/** @brief 仅供诊断使用 */
uint32_t ODrive::get_interrupt_status(int32_t irqn) {
    if ((irqn < -14) || (irqn >= 240)) {
        return 0xffffffff;
    }

    uint8_t priority = (irqn < -12)
        ? 0 // hard fault 和 NMI 的优先级总是最高
        : NVIC_GetPriority((IRQn_Type)irqn);
    uint32_t counter = GET_IRQ_COUNTER((IRQn_Type)irqn);
    bool is_enabled = (irqn < 0)
        ? true // 处理器级中断向量永远是使能的
        : NVIC->ISER[(((uint32_t)(int32_t)irqn) >> 5UL)] & (uint32_t)(1UL << (((uint32_t)(int32_t)irqn) & 0x1FUL));
    
    return priority | ((counter & 0x7ffffff) << 8) | (is_enabled ? 0x80000000 : 0);
}

/** @brief 仅供诊断使用 */
uint32_t ODrive::get_dma_status(uint8_t stream_num) {
    DMA_Stream_TypeDef* streams[] = {
        DMA1_Stream0, DMA1_Stream1, DMA1_Stream2, DMA1_Stream3, DMA1_Stream4, DMA1_Stream5, DMA1_Stream6, DMA1_Stream7,
        DMA2_Stream0, DMA2_Stream1, DMA2_Stream2, DMA2_Stream3, DMA2_Stream4, DMA2_Stream5, DMA2_Stream6, DMA2_Stream7
    };
    if (stream_num >= 16) {
        return 0xffffffff;
    }
    DMA_Stream_TypeDef* stream = streams[stream_num];
    bool is_reset = (stream->CR == 0x00000000)
                 && (stream->NDTR == 0x00000000)
                 && (stream->PAR == 0x00000000)
                 && (stream->M0AR == 0x00000000)
                 && (stream->M1AR == 0x00000000)
                 && (stream->FCR == 0x00000021);
    uint8_t channel = ((stream->CR & DMA_SxCR_CHSEL_Msk) >> DMA_SxCR_CHSEL_Pos);
    uint8_t priority = ((stream->CR & DMA_SxCR_PL_Msk) >> DMA_SxCR_PL_Pos);
    return (is_reset ? 0 : 0x80000000) | ((channel & 0x7) << 2) | (priority & 0x3);
}

uint32_t ODrive::get_gpio_states() {
    // TODO: 这里读到的是即时值，不是与控制环同步采样的值
    uint32_t val = 0;
    for (size_t i = 0; i < GPIO_COUNT; ++i) {
        val |= ((gpios[i].read() ? 1UL : 0UL) << i);
    }
    return val;
}

/**
 * @brief 由 main() 创建的主线程入口，负责完成其余外设初始化和各任务/线程的启动。
 */
static void rtos_main(void*) {
    // 初始化 USB 设备（ODrive 的 USB 不供电，板子必须另外接 DC 电源）
    MX_USB_DEVICE_Init();


    // 启动通用 ADC：用于温度测量和用户自定义模拟输入
    start_general_purpose_adc();

    //osDelay(100);
    // 初始化通信接口（依赖 axis 等全局对象已完成静态构造）
    init_communication();

    // 启动 PWM 输入捕获模块
    // 必须在通信初始化之后：init() 会检查 pwm_mappings 里的 fibre 端点是否有效
    pwm0_input.init();

    // 为绝对式编码器配置 SPI 片选引脚（TODO: 应合并进 GPIO 初始化的 switch）
    for(auto& axis : axes){
        if(axis.encoder_.config_.mode & Encoder::MODE_FLAG_ABS){
            axis.encoder_.abs_spi_cs_pin_init();
        }
    }

    // 尝试初始化栅极驱动，争取无故障启动。
    // 若失败会置故障位，随后由 idle 循环周期性重试（DRV8301 可能还没上电）。
    for(auto& axis: axes){
        axis.motor_.setup();
    }

    for(auto& axis: axes){
        axis.encoder_.setup();
    }

    for(auto& axis: axes){
        axis.acim_estimator_.idq_src_.connect_to(&axis.motor_.Idq_setpoint_);
    }

    // 启动 PWM 并打开 ADC 中断/回调：8 kHz 的 sampling_cb -> control_loop_cb 链路从这里开始运行
    start_adc_pwm();
    start_analog_thread();

    // 最多等 2s 让电机进入可无错启动的状态。这段时间是给电流传感器零偏校准
    // 收敛用的（current_meas_ 有值表示 ADC 采样链路已在出数）。
    // 若 DRV 芯片没供电则永远不会 ready，但流程仍会进入 idle 状态。
    for (size_t i = 0; i < 2000; ++i) {
        bool motors_ready = std::all_of(axes.begin(), axes.end(), [](auto& axis) {
            return axis.motor_.current_meas_.has_value();
        });
        if (motors_ready) {
            break;
        }
        osDelay(1);
    }

    for (auto& axis: axes) {
        axis.sensorless_estimator_.error_ &= ~SensorlessEstimator::ERROR_UNKNOWN_CURRENT_MEASUREMENT;
    }

    // 启动各轴的状态机线程：每个线程按 task_chain_ 依次执行校准流程，
    // 最后进入实际的闭环控制循环。
    // TODO: 需要泛化到 AXIS_COUNT != 2 的情况
    for (size_t i = 0; i < AXIS_COUNT; ++i) {
        axes[i].start_thread();
    }

    odrv.system_stats_.fully_booted = true;

    // 启动工作已全部完成，主线程删除自身以释放其栈空间（FreeRTOS 允许任务删除自己）。
    vTaskDelete(defaultTaskHandle);
}

/**
 * @brief 执行必须在任何静态初始化之前完成的早期启动任务。
 * 本函数由启动汇编代码直接调用（此时 C++ 静态构造尚未运行）。
 */
extern "C" void early_start_checks(void) {
    if(_reboot_cookie == 0xDEADFE75) {
        /* STM 内置 DFU bootloader 会打开 PB10(AUX_H) 和 PB11(AUX_L) 的内部上拉，
        * 导致制动电阻 FET 直通而烧毁；只有 ODrive 3.5 及更新板上有外部 3.3k 下拉。
        * 老板上默认禁用 DFU，但如果用户强行进入，唯一可能救回来的是时间：
        * 制动电阻栅极驱动需要约 10V 的 GVDD 才能导通，而 GVDD 由电机栅极驱动提供，
        * 系统复位后即被关闭，所以等一段时间后 GVDD 应该会降到危险电平以下。
        * 这个推断完全靠经验、不可依赖，忽略警告后果自负。
        *
        * 该循环每次迭代约 5 个周期，此时系统还跑在内部 16MHz RC 振荡器上，
        * 因此延迟约 2 秒。
        */
        for (size_t i = 0; i < (16000000UL / 5UL * 2UL); ++i) {
            __NOP();
        }
        _reboot_cookie = 0xDEADBEEF;
    }

    /* 理论上可以按需直接跳转 bootloader，不必重启，但那样需要逐个复位外设和中断
    才能让它正常工作；所以直接整片复位更简单可靠。 */
    if(_reboot_cookie == 0xDEADBEEF) {
        _reboot_cookie = 0xCAFEFEED;  // 清除 bootloader 触发标志
        __set_MSP((uintptr_t)&_estack);
        // http://www.st.com/content/ccc/resource/technical/document/application_note/6a/17/92/02/58/98/45/0c/CD00264379.pdf/files/CD00264379.pdf
        void (*builtin_bootloader)(void) = (void (*)(void))(*((uint32_t *)0x1FFF0004));
        builtin_bootloader();
    }

    /* bootloader 退出后不一定把外设状态清理干净，所以只要不能确认系统
    处于干净状态，就再复位一次 */
    if(_reboot_cookie != 42) {
        _reboot_cookie = 42;
        NVIC_SystemReset();
    }
}

/**
 * @brief 主入口，由启动汇编代码调用（此时 C 运行时与 C++ 静态构造已就绪）。
 *
 * 启动顺序（顺序不可随意调整）：
 *  1. 由芯片 UID 生成 USB 序列号（与内置 bootloader 的算法保持一致）；
 *  2. system_init()：时钟树与 Flash 接口；
 *  3. 从 NVM 读取配置并 apply（必须在 board_init() 之前，板级初始化依赖配置）；
 *  4. board_init()：板级外设初始化，并做板型/OTP 校验；
 *  5. 按配置的模式初始化各 GPIO；
 *  6. 创建信号量、事件队列；
 *  7. 创建 rtos_main 线程并启动调度器，后续初始化在 rtos_main 中完成。
 */
extern "C" int main(void) {
    // 生成 USB 序列号的算法必须与 STM 内置 USB bootloader 完全一致，
    // 这样设备在正常模式和 DFU 模式下呈现同一个序列号，上位机无需重新识别。
    uint32_t uuid0 = *(uint32_t *)(UID_BASE + 0);
    uint32_t uuid1 = *(uint32_t *)(UID_BASE + 4);
    uint32_t uuid2 = *(uint32_t *)(UID_BASE + 8);
    uint32_t uuid_mixed_part = uuid0 + uuid2;
    serial_number = ((uint64_t)uuid_mixed_part << 16) | (uint64_t)(uuid1 >> 16);

    uint64_t val = serial_number;
    for (size_t i = 0; i < 12; ++i) {
        serial_number_str[i] = "0123456789ABCDEF"[(val >> (48-4)) & 0xf];
        val <<= 4;
    }
    serial_number_str[12] = 0;

    // 初始化底层系统功能（时钟树、Flash 接口）
    system_init();

    // 从 NVM 加载配置。顺序很关键：必须在 system_init() 之后（依赖 Flash 接口），
    // 且在 board_init() 之前（板级初始化会读配置，例如 GPIO 模式、UART 使能）。
    size_t config_size = 0;
    bool success = config_manager.start_load()
            && config_read_all()
            && config_manager.finish_load(&config_size)
            && config_apply_all();
    if (success) {
        odrv.user_config_loaded_ = config_size;
    } else {
        config_clear_all();
        config_apply_all();
    }

    odrv.misconfigured_ = odrv.misconfigured_
            || (odrv.config_.enable_uart_a && !uart_a)
            || (odrv.config_.enable_uart_b && !uart_b)
            || (odrv.config_.enable_uart_c && !uart_c);

    // 初始化板级外设（同时会做板型/OTP 校验，板型不匹配会在此卡住）
    if (!board_init()) {
        for (;;); // TODO: 应给出明确报错/安全处理，而不是死循环
    }

    // 按配置的模式逐个初始化 GPIO
    for (size_t i = 0; i < GPIO_COUNT; ++i) {
        // 跳过当前板上不存在的 GPIO
        if (!get_gpio(i)) {
            continue;
        }

        ODriveIntf::GpioMode mode = odrv.config_.gpio_modes[i];

        GPIO_InitTypeDef GPIO_InitStruct;
        GPIO_InitStruct.Pin = get_gpio(i).pin_mask_;

        // 为需要复用功能的模式选择 AF 编号
        if (mode == ODriveIntf::GPIO_MODE_DIGITAL ||
            mode == ODriveIntf::GPIO_MODE_DIGITAL_PULL_UP ||
            mode == ODriveIntf::GPIO_MODE_DIGITAL_PULL_DOWN ||
            mode == ODriveIntf::GPIO_MODE_MECH_BRAKE ||
            mode == ODriveIntf::GPIO_MODE_STATUS ||
            mode == ODriveIntf::GPIO_MODE_ANALOG_IN) {
            GPIO_InitStruct.Alternate = 0;
        } else {
            auto it = std::find_if(
                    alternate_functions[i].begin(), alternate_functions[i].end(),
                    [mode](auto a) { return a.mode == mode; });

            if (it == alternate_functions[i].end()) {
                odrv.misconfigured_ = true; // 该 GPIO 不支持所选模式
                continue;
            }
            GPIO_InitStruct.Alternate = it->alternate_function;
        }

        switch (mode) {
            case ODriveIntf::GPIO_MODE_DIGITAL: {
                GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
                GPIO_InitStruct.Pull = GPIO_NOPULL;
                GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
            } break;
            case ODriveIntf::GPIO_MODE_DIGITAL_PULL_UP: {
                GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
                GPIO_InitStruct.Pull = GPIO_PULLUP;
                GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
            } break;
            case ODriveIntf::GPIO_MODE_DIGITAL_PULL_DOWN: {
                GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
                GPIO_InitStruct.Pull = GPIO_PULLDOWN;
                GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
            } break;
            case ODriveIntf::GPIO_MODE_ANALOG_IN: {
                GPIO_InitStruct.Mode = GPIO_MODE_ANALOG;
                GPIO_InitStruct.Pull = GPIO_NOPULL;
            } break;
            case ODriveIntf::GPIO_MODE_UART_A: {
                GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
                GPIO_InitStruct.Pull = (i == 0) ? GPIO_PULLDOWN : GPIO_PULLUP; // 这里大概率是反的，但为了兼容旧行为保持一致
                GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
                if (!odrv.config_.enable_uart_a) {
                    odrv.misconfigured_ = true;
                }
            } break;
            case ODriveIntf::GPIO_MODE_UART_B: {
                GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
                GPIO_InitStruct.Pull = (i == 0) ? GPIO_PULLDOWN : GPIO_PULLUP; // 这里大概率是反的，但为了兼容旧行为保持一致
                GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
                if (!odrv.config_.enable_uart_b) {
                    odrv.misconfigured_ = true;
                }
            } break;
            case ODriveIntf::GPIO_MODE_UART_C: {
                GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
                GPIO_InitStruct.Pull = (i == 0) ? GPIO_PULLDOWN : GPIO_PULLUP; // 这里大概率是反的，但为了兼容旧行为保持一致
                GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
                if (!odrv.config_.enable_uart_c) {
                    odrv.misconfigured_ = true;
                }
            } break;
            case ODriveIntf::GPIO_MODE_CAN_A: {
                GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
                GPIO_InitStruct.Pull = GPIO_NOPULL;
                GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
                if (!odrv.config_.enable_can_a) {
                    odrv.misconfigured_ = true;
                }
            } break;
            case ODriveIntf::GPIO_MODE_I2C_A: {
                GPIO_InitStruct.Mode = GPIO_MODE_AF_OD;
                GPIO_InitStruct.Pull = GPIO_PULLUP;
                GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
                if (!odrv.config_.enable_i2c_a) {
                    odrv.misconfigured_ = true;
                }
            } break;
            //case ODriveIntf::GPIO_MODE_SPI_A: { // TODO
            //} break;
            case ODriveIntf::GPIO_MODE_PWM: {
                GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
                GPIO_InitStruct.Pull = GPIO_PULLDOWN;
                GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
            } break;
            case ODriveIntf::GPIO_MODE_ENC0: {
                GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
                GPIO_InitStruct.Pull = GPIO_NOPULL;
                GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
            } break;
            case ODriveIntf::GPIO_MODE_ENC1: {
                GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
                GPIO_InitStruct.Pull = GPIO_NOPULL;
                GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
            } break;
            case ODriveIntf::GPIO_MODE_ENC2: {
                GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
                GPIO_InitStruct.Pull = GPIO_NOPULL;
                GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
            } break;
            case ODriveIntf::GPIO_MODE_MECH_BRAKE: {
                GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
                GPIO_InitStruct.Pull = GPIO_NOPULL;
                GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
            } break;
            case ODriveIntf::GPIO_MODE_STATUS: {
                GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
                GPIO_InitStruct.Pull = GPIO_NOPULL;
                GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
            } break;
            default: {
                odrv.misconfigured_ = true;
                continue;
            }
        }

        HAL_GPIO_Init(get_gpio(i).port_, &GPIO_InitStruct);
    }

    // 初始化 USB 中断用的二值信号量；先取走初始 token，让它从“无信号”状态开始。
    osSemaphoreDef(sem_usb_irq);
    sem_usb_irq = osSemaphoreCreate(osSemaphore(sem_usb_irq), 1);
    osSemaphoreWait(sem_usb_irq, 0);

    // 创建 UART 事件队列
    osMessageQDef(uart_event_queue, 4, uint32_t);
    uart_event_queue = osMessageCreate(osMessageQ(uart_event_queue), NULL);

    // 创建 USB 事件队列
    osMessageQDef(usb_event_queue, 7, uint32_t);
    usb_event_queue = osMessageCreate(osMessageQ(usb_event_queue), NULL);

    osSemaphoreDef(sem_can);
    sem_can = osSemaphoreCreate(osSemaphore(sem_can), 1);
    osSemaphoreWait(sem_can, 0);

    // 创建启动主线程（其余初始化都在 rtos_main 里完成）
    osThreadDef(defaultTask, rtos_main, osPriorityNormal, 0, stack_size_default_task / sizeof(StackType_t));
    defaultTaskHandle = osThreadCreate(osThread(defaultTask), NULL);

    // 启动调度器：此后 main 不再返回，控制流交给各 FreeRTOS 任务
    osKernelStart();
    
    for (;;);
}
