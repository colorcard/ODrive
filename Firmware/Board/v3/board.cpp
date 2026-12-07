/*
 * @brief ODrive v3.x 板级变量与初始化入口。
 *
 * 这个文件是“硬件板”和“通用电机控制代码”之间的胶水层：
 *  - 定义两颗 DRV8301、两路电机、两路编码器、限位、热敏等板级对象；
 *  - 配置 TIM1/TIM8/TIM13、ADC、DMA、SPI、UART、CAN 的引脚和中断；
 *  - 实现 8kHz 控制中断里的采样、电流读取、PWM 更新和故障检查。
 *
 * 阅读建议：先看 board_init() 的初始化顺序，再看 TIM8_UP_TIM13_IRQHandler()
 * 和 ControlLoop_IRQHandler()，这两段就是实时控制的主时间轴。
 */

#include <board.h>

#include <odrive_main.h>
#include <low_level.h>

#include <Drivers/STM32/stm32_timer.hpp>

#include <adc.h>
#include <dma.h>
#include <tim.h>
#include <usart.h>
#include <freertos_vars.h>

// TaskTimer 的全局使能标志。严格来说可以放到 task_timer.cpp，
// 但这里为了避免只为一个变量新建文件，直接放在板级文件里。
bool TaskTimer::enabled = false;

// SystemClock_Config() 由 CubeMX 生成的 main.c 提供。
extern "C" void SystemClock_Config(void);

// ODrive 把“控制中断”映射到 STM32 的 OTG_HS 中断向量上，
// 再通过 NVIC->STIR 软件触发。这样控制中断不需要占用额外的硬件外设。
#define ControlLoop_IRQHandler OTG_HS_IRQHandler
#define ControlLoop_IRQn OTG_HS_IRQn

// 这段 fake_otp 被链接到 RAM 起始地址 0x20000000。
// 生产时先用它模拟真正要写入 OTP 的板型结构，确认脚本无误后再写 OTP，
// 避免制造脚本出错时批量损坏 STM32 的一次性 OTP。
uint8_t __attribute__((section(".testdata"))) fake_otp[FLASH_OTP_END + 1 - FLASH_OTP_BASE] = {0, 0, 0, HW_VERSION_MAJOR, HW_VERSION_MINOR, HW_VERSION_VOLTAGE};

// SPI3 同时连接两颗 DRV8301 和绝对编码器，因此需要一个仲裁器
// 来串行化访问，避免多个设备同时操作总线。
Stm32SpiArbiter spi3_arbiter{&hspi3};
Stm32SpiArbiter& ext_spi_arbiter = spi3_arbiter;

// v3.x 默认使用 UART4 作为 UART_A；UART_B 预留为 USART2。
// 具体是否启用由 odrv.config_ 中的 enable_uart_a/b 决定。
UART_HandleTypeDef* uart_a = &huart4;
UART_HandleTypeDef* uart_b = &huart2; // TODO: v3.6 可通过 USART2 支持 UART_B
UART_HandleTypeDef* uart_c = nullptr;

// 两片 DRV8301 共用 EN_GATE 和 nFAULT，因此 EN 不在驱动对象里操作，
// 而是在 board_init() 里统一复位/使能。nCS 则各自独立。
Drv8301 m0_gate_driver{
    &spi3_arbiter,
    {M0_nCS_GPIO_Port, M0_nCS_Pin}, // 片选
    {}, // EN 引脚由两轴共享，在 drv8301 驱动外部统一控制
    {nFAULT_GPIO_Port, nFAULT_Pin} // nFAULT 也由两轴共享
};

Drv8301 m1_gate_driver{
    &spi3_arbiter,
    {M1_nCS_GPIO_Port, M1_nCS_Pin}, // 片选
    {}, // EN 引脚由两轴共享，在 drv8301 驱动外部统一控制
    {nFAULT_GPIO_Port, nFAULT_Pin} // nFAULT 也由两轴共享
};

// 板载 FET 热敏电阻的 Steinhart-Hart 多项式系数。
// 该多项式把 ADC 电压换算成温度，供电流降额和过温保护使用。
const float fet_thermistor_poly_coeffs[] =
    {363.93910201f, -462.15369634f, 307.55129571f, -27.72569531f};
const size_t fet_thermistor_num_coeffs = sizeof(fet_thermistor_poly_coeffs)/sizeof(fet_thermistor_poly_coeffs[1]);

// 两轴各有一个板载 FET 热敏通道。v3.3 起轴 1 的 ADC 通道从 1 改为 4。
OnboardThermistorCurrentLimiter fet_thermistors[AXIS_COUNT] = {
    {
        15, // ADC 通道
        &fet_thermistor_poly_coeffs[0], // 多项式系数
        fet_thermistor_num_coeffs // 系数个数
    }, {
#if HW_VERSION_MAJOR == 3 && HW_VERSION_MINOR >= 3
        4, // ADC 通道（v3.3+）
#else
        1, // ADC 通道（v3.1/v3.2）
#endif
        &fet_thermistor_poly_coeffs[0], // 多项式系数
        fet_thermistor_num_coeffs // 系数个数
    }
};

// 外部电机热敏电阻（如果用户接了）由这两个对象管理；
// 具体 GPIO 和多项式参数在运行时由配置设置。
OffboardThermistorCurrentLimiter motor_thermistors[AXIS_COUNT];

// Motor 对象把“定时器、电流采样、栅极驱动、热敏”绑定到一根轴上。
// M0 使用 TIM1，M1 使用 TIM8；两者都是三相互补 PWM。
Motor motors[AXIS_COUNT] = {
    {
        &htim1, // PWM 定时器
        0b110, // 电流采样通道掩码：使用 B、C 两相，A 相由 -B-C 重建
        1.0f / SHUNT_RESISTANCE, // 分流电导 [S]
        m0_gate_driver, // 栅极驱动
        m0_gate_driver, // 运放/电流采样也由 DRV8301 提供
        fet_thermistors[0],
        motor_thermistors[0]
    },
    {
        &htim8, // PWM 定时器
        0b110, // 电流采样通道掩码：使用 B、C 两相
        1.0f / SHUNT_RESISTANCE, // 分流电导 [S]
        m1_gate_driver, // 栅极驱动
        m1_gate_driver, // 运放/电流采样也由 DRV8301 提供
        fet_thermistors[1],
        motor_thermistors[1]
    }
};

// 增量编码器使用 TIM3/TIM4 的编码器接口模式。
// Z 相可选，用于 index 搜索；A/B 相用于正交计数。
Encoder encoders[AXIS_COUNT] = {
    {
        &htim3, // 编码器定时器
        {M0_ENC_Z_GPIO_Port, M0_ENC_Z_Pin}, // index 引脚
        {M0_ENC_A_GPIO_Port, M0_ENC_A_Pin}, // hall A / 编码器 A
        {M0_ENC_B_GPIO_Port, M0_ENC_B_Pin}, // hall B / 编码器 B
        {M0_ENC_Z_GPIO_Port, M0_ENC_Z_Pin}, // hall C / 编码器 Z
        &spi3_arbiter // 绝对 SPI 编码器与 DRV8301 共用 SPI3
    },
    {
        &htim4, // 编码器定时器
        {M1_ENC_Z_GPIO_Port, M1_ENC_Z_Pin}, // index 引脚
        {M1_ENC_A_GPIO_Port, M1_ENC_A_Pin}, // hall A / 编码器 A
        {M1_ENC_B_GPIO_Port, M1_ENC_B_Pin}, // hall B / 编码器 B
        {M1_ENC_Z_GPIO_Port, M1_ENC_Z_Pin}, // hall C / 编码器 Z
        &spi3_arbiter // 绝对 SPI 编码器与 DRV8301 共用 SPI3
    }
};

// 每个轴有 min/max 两个限位；两轴共 4 个。
// TODO: 这部分没有硬件依赖，后续应按配置动态分配，而不是固定数组。
Endstop endstops[2 * AXIS_COUNT];
MechanicalBrake mechanical_brakes[AXIS_COUNT];

// 无感估计器、控制器和梯形轨迹规划器都是“每轴一个”的软件组件。
SensorlessEstimator sensorless_estimators[AXIS_COUNT];
Controller controllers[AXIS_COUNT];
TrapezoidalTrajectory trap[AXIS_COUNT];

// Axis 是每轴的总入口：它把编码器、控制器、电机、轨迹、限位和抱闸
// 组合成一个状态机。板级只负责把对应对象引用传进去。
std::array<Axis, AXIS_COUNT> axes{{
    {
        0, // 轴号
        1, // step GPIO
        2, // dir GPIO
        (osPriority)(osPriorityHigh + (osPriority)1), // 轴任务优先级（比通信任务高）
        encoders[0], // 编码器
        sensorless_estimators[0], // 无感估计器
        controllers[0], // 控制器
        motors[0], // 电机
        trap[0], // 梯形轨迹
        endstops[0], endstops[1], // 最小/最大限位
        mechanical_brakes[0], // 机械抱闸
    },
    {
        1, // 轴号
#if HW_VERSION_MAJOR == 3 && HW_VERSION_MINOR >= 5
        7, // step GPIO（v3.5+）
        8, // dir GPIO（v3.5+）
#else
        3, // step GPIO（v3.1-v3.4）
        4, // dir GPIO（v3.1-v3.4）
#endif
        osPriorityHigh, // 轴任务优先级
        encoders[1], // 编码器
        sensorless_estimators[1], // 无感估计器
        controllers[1], // 控制器
        motors[1], // 电机
        trap[1], // 梯形轨迹
        endstops[2], endstops[3], // 最小/最大限位
        mechanical_brakes[1], // 机械抱闸
    },
}};



// GPIO 表按板版本区分。数组下标就是软件里的 GPIO 编号；
// 下标 0 是占位，保证软件编号与 PCB 丝印的 GPIO1..GPIO8 对齐。
// 不存在的 GPIO 用 {nullptr, 0} 占位，保持编号不跳变。
#if (HW_VERSION_MINOR == 1) || (HW_VERSION_MINOR == 2)
Stm32Gpio gpios[] = {
    {nullptr, 0}, // 占位 GPIO0，使 PCB 丝印和软件编号一致

    {GPIOB, GPIO_PIN_2}, // GPIO1
    {GPIOA, GPIO_PIN_5}, // GPIO2
    {GPIOA, GPIO_PIN_4}, // GPIO3
    {GPIOA, GPIO_PIN_3}, // GPIO4
    {nullptr, 0}, // GPIO5（此板不存在）
    {nullptr, 0}, // GPIO6（此板不存在）
    {nullptr, 0}, // GPIO7（此板不存在）
    {nullptr, 0}, // GPIO8（此板不存在）

    {GPIOB, GPIO_PIN_4}, // ENC0_A
    {GPIOB, GPIO_PIN_5}, // ENC0_B
    {GPIOA, GPIO_PIN_15}, // ENC0_Z
    {GPIOB, GPIO_PIN_6}, // ENC1_A
    {GPIOB, GPIO_PIN_7}, // ENC1_B
    {GPIOB, GPIO_PIN_3}, // ENC1_Z
    {GPIOB, GPIO_PIN_8}, // CAN_R
    {GPIOB, GPIO_PIN_9}, // CAN_D
};
#elif (HW_VERSION_MINOR == 3) || (HW_VERSION_MINOR == 4)
Stm32Gpio gpios[] = {
    {nullptr, 0}, // 占位 GPIO0，使 PCB 丝印和软件编号一致

    {GPIOA, GPIO_PIN_0}, // GPIO1
    {GPIOA, GPIO_PIN_1}, // GPIO2
    {GPIOA, GPIO_PIN_2}, // GPIO3
    {GPIOA, GPIO_PIN_3}, // GPIO4
    {GPIOB, GPIO_PIN_2}, // GPIO5
    {nullptr, 0}, // GPIO6（此板不存在）
    {nullptr, 0}, // GPIO7（此板不存在）
    {nullptr, 0}, // GPIO8（此板不存在）

    {GPIOB, GPIO_PIN_4}, // ENC0_A
    {GPIOB, GPIO_PIN_5}, // ENC0_B
    {GPIOA, GPIO_PIN_15}, // ENC0_Z
    {GPIOB, GPIO_PIN_6}, // ENC1_A
    {GPIOB, GPIO_PIN_7}, // ENC1_B
    {GPIOB, GPIO_PIN_3}, // ENC1_Z
    {GPIOB, GPIO_PIN_8}, // CAN_R
    {GPIOB, GPIO_PIN_9}, // CAN_D
};
#elif (HW_VERSION_MINOR == 5) || (HW_VERSION_MINOR == 6)
Stm32Gpio gpios[GPIO_COUNT] = {
    {nullptr, 0}, // 占位 GPIO0，使 PCB 丝印和软件编号一致

    {GPIOA, GPIO_PIN_0}, // GPIO1
    {GPIOA, GPIO_PIN_1}, // GPIO2
    {GPIOA, GPIO_PIN_2}, // GPIO3
    {GPIOA, GPIO_PIN_3}, // GPIO4
    {GPIOC, GPIO_PIN_4}, // GPIO5
    {GPIOB, GPIO_PIN_2}, // GPIO6
    {GPIOA, GPIO_PIN_15}, // GPIO7
    {GPIOB, GPIO_PIN_3}, // GPIO8
    
    {GPIOB, GPIO_PIN_4}, // ENC0_A
    {GPIOB, GPIO_PIN_5}, // ENC0_B
    {GPIOC, GPIO_PIN_9}, // ENC0_Z
    {GPIOB, GPIO_PIN_6}, // ENC1_A
    {GPIOB, GPIO_PIN_7}, // ENC1_B
    {GPIOC, GPIO_PIN_15}, // ENC1_Z
    {GPIOB, GPIO_PIN_8}, // CAN_R
    {GPIOB, GPIO_PIN_9}, // CAN_D
};
#else
#error "unknown GPIOs"
#endif

// 每个 GPIO 最多可切换到 3 种复用功能。
// 例如 GPIO1/2 可做 UART4 或 TIM5 PWM 输入；
// ENC1_A/B 与 CAN_R/D 还可切到 I2C1。
std::array<GpioFunction, 3> alternate_functions[GPIO_COUNT] = {
    /* GPIO0（不存在）： */ {{}},

#if HW_VERSION_MINOR >= 3
    /* GPIO1: */ {{{ODrive::GPIO_MODE_UART_A, GPIO_AF8_UART4}, {ODrive::GPIO_MODE_PWM, GPIO_AF2_TIM5}}},
    /* GPIO2: */ {{{ODrive::GPIO_MODE_UART_A, GPIO_AF8_UART4}, {ODrive::GPIO_MODE_PWM, GPIO_AF2_TIM5}}},
    /* GPIO3: */ {{{ODrive::GPIO_MODE_UART_B, GPIO_AF7_USART2}, {ODrive::GPIO_MODE_PWM, GPIO_AF2_TIM5}}},
#else
    /* GPIO1: */ {{}},
    /* GPIO2: */ {{}},
    /* GPIO3: */ {{}},
#endif

    /* GPIO4: */ {{{ODrive::GPIO_MODE_UART_B, GPIO_AF7_USART2}, {ODrive::GPIO_MODE_PWM, GPIO_AF2_TIM5}}},
    /* GPIO5: */ {{}},
    /* GPIO6: */ {{}},
    /* GPIO7: */ {{}},
    /* GPIO8: */ {{}},
    /* ENC0_A: */ {{{ODrive::GPIO_MODE_ENC0, GPIO_AF2_TIM3}}},
    /* ENC0_B: */ {{{ODrive::GPIO_MODE_ENC0, GPIO_AF2_TIM3}}},
    /* ENC0_Z: */ {{}},
    /* ENC1_A: */ {{{ODrive::GPIO_MODE_I2C_A, GPIO_AF4_I2C1}, {ODrive::GPIO_MODE_ENC1, GPIO_AF2_TIM4}}},
    /* ENC1_B: */ {{{ODrive::GPIO_MODE_I2C_A, GPIO_AF4_I2C1}, {ODrive::GPIO_MODE_ENC1, GPIO_AF2_TIM4}}},
    /* ENC1_Z: */ {{}},
    /* CAN_R: */ {{{ODrive::GPIO_MODE_CAN_A, GPIO_AF9_CAN1}, {ODrive::GPIO_MODE_I2C_A, GPIO_AF4_I2C1}}},
    /* CAN_D: */ {{{ODrive::GPIO_MODE_CAN_A, GPIO_AF9_CAN1}, {ODrive::GPIO_MODE_I2C_A, GPIO_AF4_I2C1}}},
};

// PWM 输入使用 TIM5 捕获。数组元素对应 GPIO 编号；
// 0 表示该通道不使用。v3.1/v3.2 的引脚映射与 v3.3+ 不同。
#if HW_VERSION_MINOR <= 2
PwmInput pwm0_input{&htim5, {0, 0, 0, 4}}; // 0 表示未使用
#else
PwmInput pwm0_input{&htim5, {1, 2, 3, 4}};
#endif

extern USBD_HandleTypeDef hUsbDeviceFS;
USBD_HandleTypeDef& usb_dev_handle = hUsbDeviceFS;

// 比较 OTP 中的板型字段与编译时写入的 HW_VERSION_*。
// 这三个字节分别是大版本、小版本和电压变体。
bool check_board_version(const uint8_t* otp_ptr) {
    return (otp_ptr[3] == HW_VERSION_MAJOR) &&
           (otp_ptr[4] == HW_VERSION_MINOR) &&
           (otp_ptr[5] == HW_VERSION_VOLTAGE);
}

// 最早期初始化：时钟、Flash 接口、SysTick，然后校验板型。
// 如果 OTP 还没写过（首字节 0xff），就使用 RAM 里的 fake_otp；
// 这样空白 OTP 的板子也能用编译时板型启动。
void system_init() {
    // 复位外设，初始化 Flash 接口和 SysTick。
    HAL_Init();

    // 配置 168MHz 系统时钟。
    SystemClock_Config();

    // OTP 为空时，用 RAM 中的 fake_otp 代替。
    const uint8_t* otp_ptr = (const uint8_t*)FLASH_OTP_BASE;
    if (*otp_ptr == 0xff) {
        otp_ptr = fake_otp;
    }

    // 固件编译时板型必须与实际板子一致；不一致就停在这里，
    // 避免用错误的电压/引脚配置驱动功率级。
    if (!check_board_version(otp_ptr)) {
        for (;;);
    }
}

bool board_init() {
    // 按依赖顺序初始化 CubeMX 生成的外设。
    // 先 GPIO/DMA/ADC/TIM，再 SPI、制动定时器和捕获定时器。
    MX_GPIO_Init();
    MX_DMA_Init();
    MX_ADC1_Init();
    MX_ADC2_Init();
    MX_TIM1_Init();
    MX_TIM8_Init();
    MX_TIM3_Init();
    MX_TIM4_Init();
    MX_SPI3_Init();
    MX_ADC3_Init();
    MX_TIM2_Init();
    MX_TIM5_Init();
    MX_TIM13_Init();

    // 外部中断线用于 GPIO 边沿（step/dir、index 等）。
    // 具体哪条线启用由 stm32_gpio.cpp 根据 GPIO 模式决定；
    // 这里先统一设置优先级并使能中断向量。
    HAL_NVIC_SetPriority(EXTI0_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(EXTI0_IRQn);
    HAL_NVIC_SetPriority(EXTI1_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(EXTI1_IRQn);
    HAL_NVIC_SetPriority(EXTI2_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(EXTI2_IRQn);
    HAL_NVIC_SetPriority(EXTI3_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(EXTI3_IRQn);
    HAL_NVIC_SetPriority(EXTI4_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(EXTI4_IRQn);
    HAL_NVIC_SetPriority(EXTI9_5_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(EXTI9_5_IRQn);
    HAL_NVIC_SetPriority(EXTI15_10_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(EXTI15_10_IRQn);

    // 控制中断优先级 5：低于 TIM8 更新中断，但高于普通通信任务。
    // 它由 TIM8 更新中断通过 NVIC->STIR 软件触发。
    HAL_NVIC_SetPriority(ControlLoop_IRQn, 5, 0);
    HAL_NVIC_EnableIRQ(ControlLoop_IRQn);

    // TIM8 更新中断优先级 0（最高）。它负责采样编码器、
    // 维护时间戳，并触发 8kHz 控制中断。
    HAL_NVIC_SetPriority(TIM8_UP_TIM13_IRQn, 0, 0);
    HAL_NVIC_EnableIRQ(TIM8_UP_TIM13_IRQn);

    // UART 是否启用由配置决定；这里只设置波特率并调用 CubeMX 初始化。
    if (odrv.config_.enable_uart_a) {
        uart_a->Init.BaudRate = odrv.config_.uart_a_baudrate;
        MX_UART4_Init();
    }

    if (odrv.config_.enable_uart_b) {
        uart_b->Init.BaudRate = odrv.config_.uart_b_baudrate;
        MX_USART2_UART_Init();
    }

    if (odrv.config_.enable_i2c_a) {
        // I2C 地址由 GPIO3/4/5 的上拉/下拉状态决定：
        // 先切成输入上拉，再读三个引脚拼出 3 位地址。
        get_gpio(3).config(GPIO_MODE_INPUT, GPIO_PULLUP);
        get_gpio(4).config(GPIO_MODE_INPUT, GPIO_PULLUP);
        get_gpio(5).config(GPIO_MODE_INPUT, GPIO_PULLUP);

        osDelay(1); // 历史遗留的短延时，实际作用很小。
        i2c_stats_.addr = (0xD << 3);
        i2c_stats_.addr |= get_gpio(3).read() ? 0x1 : 0;
        i2c_stats_.addr |= get_gpio(4).read() ? 0x2 : 0;
        i2c_stats_.addr |= get_gpio(5).read() ? 0x4 : 0;
        MX_I2C1_Init(i2c_stats_.addr);
    }

    if (odrv.config_.enable_can_a) {
        // CAN 初始化会先占用自己的 GPIO 复用功能。
        // 如果后面的 GPIO 模式配置又把它们改回普通模式，CAN 就不能工作，
        // 因此这里检查 GPIO15/16 是否仍配置为 CAN_A，否则标记 misconfigured。
        if (odrv.config_.gpio_modes[15] != ODriveIntf::GPIO_MODE_CAN_A || odrv.config_.gpio_modes[16] != ODriveIntf::GPIO_MODE_CAN_A) {
            odrv.misconfigured_ = true;
        }
    }

    // 调试器暂停内核时，冻结 TIM1/TIM8/TIM13，
    // 防止 CPU 停住但 PWM 还在输出。
    __HAL_DBGMCU_FREEZE_TIM1();
    __HAL_DBGMCU_FREEZE_TIM8();
    __HAL_DBGMCU_FREEZE_TIM13();

    Stm32Gpio drv_enable_gpio = {EN_GATE_GPIO_Port, EN_GATE_Pin};

    // 复位两片 DRV8301。EN_GATE 不仅控制功率级，也控制 DRV 的 SPI 接口，
    // 所以必须等它稳定后再访问 DRV 寄存器。
    drv_enable_gpio.write(false);
    delay_us(40); // 完整复位要求 EN 至少拉低 20us
    drv_enable_gpio.write(true);
    delay_us(20000); // 等待 DRV8301 内部上电和 SPI 接口就绪

    return true;
}

void start_timers() {
    CRITICAL_SECTION() {
        // 启动定时器前先临时关闭 ADC 触发，避免初始化过程中
        // 定时器一跑就产生一次不完整的 ADC 转换。
        hadc1.Instance->CR2 &= ~(ADC_CR2_JEXTEN);
        hadc2.Instance->CR2 &= ~(ADC_CR2_EXTEN | ADC_CR2_JEXTEN);
        hadc3.Instance->CR2 &= ~(ADC_CR2_EXTEN | ADC_CR2_JEXTEN);

        /*
         * 同步 TIM1、TIM8 和 TIM13：
         *  1. TIM1 的三角载波比 TIM8 超前 90°；
         *  2. TIM13 每次重装与 TIM1 的下溢更新对齐，用于任务耗时测量。
         */
        Stm32Timer::start_synchronously<3>(
            {&htim1, &htim8, &htim13},
            {TIM1_INIT_COUNT, 0, TIM1_INIT_COUNT / 2 /* TIM13 的时钟只有 TIM1 的一半 */}
        );

        // 重新打开 ADC 的外部触发：注入组在定时器事件上升沿采样。
        hadc1.Instance->CR2 |= (ADC_EXTERNALTRIGINJECCONVEDGE_RISING);
        hadc2.Instance->CR2 |= (ADC_EXTERNALTRIGCONVEDGE_RISING | ADC_EXTERNALTRIGINJECCONVEDGE_RISING);
        hadc3.Instance->CR2 |= (ADC_EXTERNALTRIGCONVEDGE_RISING | ADC_EXTERNALTRIGINJECCONVEDGE_RISING);

        // 清掉启动前可能残留的 ADC 标志，避免第一次控制中断误判。
        __HAL_ADC_CLEAR_FLAG(&hadc1, ADC_FLAG_JEOC);
        __HAL_ADC_CLEAR_FLAG(&hadc2, ADC_FLAG_JEOC);
        __HAL_ADC_CLEAR_FLAG(&hadc3, ADC_FLAG_JEOC);
        __HAL_ADC_CLEAR_FLAG(&hadc1, ADC_FLAG_EOC);
        __HAL_ADC_CLEAR_FLAG(&hadc2, ADC_FLAG_EOC);
        __HAL_ADC_CLEAR_FLAG(&hadc3, ADC_FLAG_EOC);
        __HAL_ADC_CLEAR_FLAG(&hadc1, ADC_FLAG_OVR);
        __HAL_ADC_CLEAR_FLAG(&hadc2, ADC_FLAG_OVR);
        __HAL_ADC_CLEAR_FLAG(&hadc3, ADC_FLAG_OVR);
        
        __HAL_TIM_CLEAR_IT(&htim8, TIM_IT_UPDATE);
        __HAL_TIM_ENABLE_IT(&htim8, TIM_IT_UPDATE);
    }
}

// 从 ADC 读取两轴相电流和母线电压。
//
// v3.x 使用两分流采样：只测 B、C 两相，A 相由基尔霍夫电流定律
// 重建为 -iB - iC。M0 使用 ADC2/3 的注入组，M1 使用 ADC2/3 的常规组。
// 读取成功后必须清标志，否则下一拍会误判为“ADC 未完成”。
static bool fetch_and_reset_adcs(
        std::optional<Iph_ABC_t>* current0,
        std::optional<Iph_ABC_t>* current1) {
    // 等待本拍所有需要的 ADC 转换完成：
    // ADC1 注入组（母线电压），ADC2/3 的注入组和常规组。
    bool all_adcs_done = (ADC1->SR & ADC_SR_JEOC) == ADC_SR_JEOC
        && (ADC2->SR & (ADC_SR_EOC | ADC_SR_JEOC)) == (ADC_SR_EOC | ADC_SR_JEOC)
        && (ADC3->SR & (ADC_SR_EOC | ADC_SR_JEOC)) == (ADC_SR_EOC | ADC_SR_JEOC);
    if (!all_adcs_done) {
        return false;
    }

    // ADC1 注入组第一路是母线电压采样。
    vbus_sense_adc_cb(ADC1->JDR1);

    // M0：B/C 相来自 ADC2/3 注入组数据寄存器。
    if (m0_gate_driver.is_ready()) {
        std::optional<float> phB = motors[0].phase_current_from_adcval(ADC2->JDR1);
        std::optional<float> phC = motors[0].phase_current_from_adcval(ADC3->JDR1);
        if (phB.has_value() && phC.has_value()) {
            *current0 = {-*phB - *phC, *phB, *phC};
        }
    }

    // M1：B/C 相来自 ADC2/3 常规组数据寄存器。
    if (m1_gate_driver.is_ready()) {
        std::optional<float> phB = motors[1].phase_current_from_adcval(ADC2->DR);
        std::optional<float> phC = motors[1].phase_current_from_adcval(ADC3->DR);
        if (phB.has_value() && phC.has_value()) {
            *current1 = {-*phB - *phC, *phB, *phC};
        }
    }
    
    // 清注入/常规/溢出标志，准备下一拍。
    ADC1->SR = ~(ADC_SR_JEOC);
    ADC2->SR = ~(ADC_SR_EOC | ADC_SR_JEOC | ADC_SR_OVR);
    ADC3->SR = ~(ADC_SR_EOC | ADC_SR_JEOC | ADC_SR_OVR);

    return true;
}

extern "C" {

// 下面这些是 HAL 的 SPI 完成回调。
// SPI3 是共享总线，一次传输结束后通知仲裁器，让下一个设备继续。
void HAL_SPI_TxCpltCallback(SPI_HandleTypeDef *hspi) {
    HAL_SPI_TxRxCpltCallback(hspi);
}

void HAL_SPI_RxCpltCallback(SPI_HandleTypeDef *hspi) {
    HAL_SPI_TxRxCpltCallback(hspi);
}

void HAL_SPI_TxRxCpltCallback(SPI_HandleTypeDef *hspi) {
    if (hspi == &hspi3) {
        spi3_arbiter.on_complete();
    }
}

// TIM5 输入捕获中断：用于 RC PWM 输入解码。
void TIM5_IRQHandler(void) {
    COUNT_IRQ(TIM5_IRQn);
    pwm0_input.on_capture();
}

volatile uint32_t timestamp_ = 0;
volatile bool counting_down_ = false;

// TIM8 更新中断：整个 8kHz 实时循环的节拍源。
//
// TIM8 中心对齐计数，向上/向下各产生一次更新事件。
//  - 向上计数：ADC 刚在 SVM 零矢量附近采样，读到的就是“真实电流”，
//    因此执行采样回调并软件触发控制中断；
//  - 向下计数：对应 SVM 零矢量，电流应为零，用来做 ADC 零偏校准。
void TIM8_UP_TIM13_IRQHandler(void) {
    COUNT_IRQ(TIM8_UP_TIM13_IRQn);
    
    // 进入本函数时距离定时器更新事件大约 21-23 个时钟周期。
    __HAL_TIM_CLEAR_IT(&htim8, TIM_IT_UPDATE);

    // 读取当前计数方向。方向必须每次更新都交替，
    // 否则说明丢失了一次 TIM8 更新事件。
    bool counting_down = TIM8->CR1 & TIM_CR1_DIR;

    bool timer_update_missed = (counting_down_ == counting_down);
    if (timer_update_missed) {
        motors[0].disarm_with_error(Motor::ERROR_TIMER_UPDATE_MISSED);
        motors[1].disarm_with_error(Motor::ERROR_TIMER_UPDATE_MISSED);
        return;
    }
    counting_down_ = counting_down;

    // 维护 32 位时间戳，供控制环计算相位补偿和超时判断。
    timestamp_ += TIM_1_8_PERIOD_CLOCKS * (TIM_1_8_RCR + 1);

    if (!counting_down) {
        TaskTimer::enabled = odrv.task_timers_armed_;
        // 向上计数：采样编码器，然后触发 8kHz 控制中断。
        odrv.sampling_cb();
        NVIC->STIR = ControlLoop_IRQn;
    } else {
        // 向下计数：先把六路 PWM 比较值预置为 50%。
        // 如果控制中断及时完成，会在本拍生效前覆盖这些值；
        // 如果控制中断超时，至少不会输出上一拍的旧占空比。
        TIM1->CCR1 =
        TIM1->CCR2 =
        TIM1->CCR3 =
        TIM8->CCR1 =
        TIM8->CCR2 =
        TIM8->CCR3 =
            TIM_1_8_PERIOD_CLOCKS / 2;
    }
}

// 8kHz 控制中断：读取电流、运行控制环、更新 PWM。
//
// 时间顺序（同一拍内）：
//   1. 读取本拍 ADC 电流/母线电压；
//   2. 把电流送入 Motor 的电流环；
//   3. 运行 ODrive::control_loop_cb()，完成编码器、外环和 FOC；
//   4. 等待下一次 ADC 零偏样本；
//   5. 更新 PWM 比较值；
//   6. 检查本拍是否在下一个 TIM8 更新前完成，否则报 deadline missed。
void ControlLoop_IRQHandler(void) {
    COUNT_IRQ(ControlLoop_IRQn);
    uint32_t timestamp = timestamp_;

    // 读取本拍相电流；任何 ADC 标志不完整都视为时序错误。
    std::optional<Iph_ABC_t> current0;
    std::optional<Iph_ABC_t> current1;

    if (!fetch_and_reset_adcs(&current0, &current1)) {
        motors[0].disarm_with_error(Motor::ERROR_BAD_TIMING);
        motors[1].disarm_with_error(Motor::ERROR_BAD_TIMING);
    }

    // 如果主输出 MOE 没开，功率级没有真正开关，低侧 FET 不导通，
    // 此时测不到真实电流。先按 0 处理，避免把无效电流送进 FOC 启动。
    if (!(TIM1->BDTR & TIM_BDTR_MOE_Msk)) {
        current0 = {0.0f, 0.0f};
    }
    if (!(TIM8->BDTR & TIM_BDTR_MOE_Msk)) {
        current1 = {0.0f, 0.0f};
    }

    // M0 的采样时间戳比控制基准早 TIM1_INIT_COUNT；
    // M1 与基准对齐。这个偏移来自 TIM1/TIM8 的 90° 相位关系。
    motors[0].current_meas_cb(timestamp - TIM1_INIT_COUNT, current0);
    motors[1].current_meas_cb(timestamp, current1);

    // 运行通用控制回调：编码器更新、外环、FOC、保护检查都在这里。
    odrv.control_loop_cb(timestamp);

    // 此时下一次 ADC 常规组转换应该已经完成；
    // 这里忙等 ADC2 EOC，作为零偏采样的同步点。
    MEASURE_TIME(odrv.task_times_.dc_calib_wait) {
        while (!(ADC2->SR & ADC_SR_EOC));
    }

    if (!fetch_and_reset_adcs(&current0, &current1)) {
        motors[0].disarm_with_error(Motor::ERROR_BAD_TIMING);
        motors[1].disarm_with_error(Motor::ERROR_BAD_TIMING);
    }

    // 用零矢量附近的采样更新 ADC 零偏。
    motors[0].dc_calib_cb(timestamp + TIM_1_8_PERIOD_CLOCKS * (TIM_1_8_RCR + 1) - TIM1_INIT_COUNT, current0);
    motors[1].dc_calib_cb(timestamp + TIM_1_8_PERIOD_CLOCKS * (TIM_1_8_RCR + 1), current1);

    // 计算并写入下一拍 PWM 比较值。
    motors[0].pwm_update_cb(timestamp + 3 * TIM_1_8_PERIOD_CLOCKS * (TIM_1_8_RCR + 1) - TIM1_INIT_COUNT);
    motors[1].pwm_update_cb(timestamp + 3 * TIM_1_8_PERIOD_CLOCKS * (TIM_1_8_RCR + 1));

    // 正常情况下，从进入本函数到此刻，TIM8 更新中断应该恰好发生一次。
    // 如果时间戳没有前进一个周期，说明控制中断超时，必须撤销输出。
    if (timestamp_ != timestamp + TIM_1_8_PERIOD_CLOCKS * (TIM_1_8_RCR + 1)) {
        motors[0].disarm_with_error(Motor::ERROR_CONTROL_DEADLINE_MISSED);
        motors[1].disarm_with_error(Motor::ERROR_CONTROL_DEADLINE_MISSED);
    }

    odrv.task_timers_armed_ = odrv.task_timers_armed_ && !TaskTimer::enabled;
    TaskTimer::enabled = false;
}

// I2C 事件/错误中断转交给 HAL 处理。
void I2C1_EV_IRQHandler(void) {
    COUNT_IRQ(I2C1_EV_IRQn);
    HAL_I2C_EV_IRQHandler(&hi2c1);
}

void I2C1_ER_IRQHandler(void) {
    COUNT_IRQ(I2C1_ER_IRQn);
    HAL_I2C_ER_IRQHandler(&hi2c1);
}

// USB OTG FS 中断：CDC/原生 USB 通信的底层入口。
extern PCD_HandleTypeDef hpcd_USB_OTG_FS; // 定义在 usbd_conf.c
void OTG_FS_IRQHandler(void) {
    COUNT_IRQ(OTG_FS_IRQn);
    HAL_PCD_IRQHandler(&hpcd_USB_OTG_FS);
}

}
