/*
* 从 NVM 批量加载/保存多个对象的辅助实现。
* 
* NVM 中按顺序存放任意对象的逐字节拷贝，
* 这些对象的类型通过模板参数传给 Config<Ts...>。
*/

/* Includes ------------------------------------------------------------------*/

#include <stdint.h>
#include <stdlib.h>

#include <Drivers/STM32/stm32_nvm.h>
#include <fibre/../../crc.hpp>


/* Private defines -----------------------------------------------------------*/
#define CONFIG_CRC16_INIT 0xabcd
#define CONFIG_CRC16_POLYNOMIAL 0x3d65

/* Private macros ------------------------------------------------------------*/
/* Private typedef -----------------------------------------------------------*/
/* Global constant data ------------------------------------------------------*/
/* Global variables ----------------------------------------------------------*/
/* Private constant data -----------------------------------------------------*/

// 重要：如果改动、重排或以其他方式修改了配置结构体的字段而总长度没变，
// 务必把这个版本号加一，否则旧配置会被当成新配置读进来。
static constexpr uint16_t config_version = 0x0001;

/* Private variables ---------------------------------------------------------*/
/* Private function prototypes -----------------------------------------------*/
/* Function implementations --------------------------------------------------*/

/**
 * @brief 管理配置在 NVM 中的加载与保存
 * 
 * 加载流程：
 *  1. start_load()
 *  2. read()（按需调用多次）
 *  3. finish_load()（确认所有读取都成功、且末尾 CRC 校验通过）
 * 
 * 保存流程：
 *  1. prepare_store()
 *  2. write()（按需调用多次）
 *  3. start_store()
 *  4. write()（与前面完全相同的顺序）
 *  5. finish_store()
 * 
 * 保存要走两遍：第一遍只统计总长度，第二遍才真正写入。
 * 如果两遍之间长度变大，finish_store() 会返回错误。
 */
class ConfigManager {
public:
    /**
     * @brief 开始一次加载。
     * 任何时候都可以调用，即使上一次加载还没做完也会重新开始。
     */
    bool start_load() {
        if (NVM_init() != 0) {
            return (load_state = kLoadStateFailed), false;
        }
        load_offset = 0;
        // 用 CRC 初值异或版本号，这样版本号本身也参与校验
        load_crc16 = CONFIG_CRC16_INIT ^ config_version;
        load_state = kLoadStateInProgress;
        return true;
    }

    /**
     * @brief 从 NVM 读取下一块数据。
     * 注意：即使读到的是无效数据，这里也可能返回 true；
     * 最终结论要等 finish_load() 的返回值。
     */
    template<typename T>
    bool read(T* val) {
        // 1 即 kLoadStateInProgress
        if (load_state != 1) {
            return (load_state = kLoadStateFailed), false;
        }
        size_t size = sizeof(T);
        if (NVM_read(load_offset, (uint8_t *)val, size) != 0)
            return (load_state = kLoadStateFailed), false;
        // 边读边累加 CRC，避免二次遍历
        load_crc16 = calc_crc16<CONFIG_CRC16_POLYNOMIAL>(load_crc16, (uint8_t *)val, size);
        load_offset += size;
        return true;
    }

    /**
     * @brief 检查加载操作的最终结果。
     * 返回 false 时，之前 read() 读到的内容可能是无效数据（旧版本或不完整）。
     */
    bool finish_load(size_t* occupied_size) {
        if (occupied_size) {
            // 末尾还有 2 字节 CRC
            *occupied_size = load_offset + 2;
        }

        uint16_t crc16_calculated = load_crc16;
        uint16_t crc16_loaded;
        if (!read(&crc16_loaded)) {
            return (load_state = kLoadStateFailed), false;
        }
        bool result = (load_state == 1) && (crc16_loaded == crc16_calculated);
        load_state = kLoadStateIdle;
        return result;
    }

    /**
     * @brief 开始准备一次新的保存操作（第一遍：只统计长度）。
     */
    bool prepare_store() {
        if (store_state != kStoreStateIdle) {
            // 理论上可以从其他状态重新开始，但为了保险起见直接判失败
            return (store_state = kStoreStateFailed), false;
        }
        store_offset = 0;
        store_crc16 = CONFIG_CRC16_INIT ^ config_version;
        store_state = kStoreStatePreparing;
        return true;
    }

    template<typename T>
    bool write(T* val) {
        // 第一遍只累加偏移和 CRC，第二遍才真正写 NVM
        if (store_state == kStoreStateInProgress) {
            if (NVM_write(store_offset, (uint8_t*)val, sizeof(T)) != 0) {
                return (store_state = kStoreStateFailed), false;
            }
        } else if (store_state != kStoreStatePreparing) {
            return (store_state = kStoreStateFailed), false;
        }
        store_crc16 = calc_crc16<CONFIG_CRC16_POLYNOMIAL>(store_crc16, (uint8_t *)val, sizeof(T));
        store_offset += sizeof(T);
        return true;
    }

    /**
     * @brief 结束第一遍（统计长度）并开始真正的写入。
     */
    bool start_store(size_t* occupied_size) {
        if (occupied_size) {
            *occupied_size = store_offset + 2;
        }

        if (store_state != kStoreStatePreparing) {
            return (store_state = kStoreStateFailed), false;
        }
        store_offset += 2; // 末尾的 CRC16 也占空间
        if (store_offset > NVM_get_max_write_length()) {
            return (store_state = kStoreStateFailed), false;
        }
        if (NVM_start_write(store_offset) != 0) {
            return (store_state = kStoreStateFailed), false;
        }
        // 重新从头写，偏移和 CRC 都复位
        store_offset = 0;
        store_crc16 = CONFIG_CRC16_INIT ^ config_version;
        store_state = kStoreStateInProgress;
        return true;
    }

    /**
     * @brief 提交保存操作。
     * 成功则新配置已写入；失败则旧配置保持原样（不会出现半新半旧的配置）。
     */
    bool finish_store() {
        uint16_t crc16 = store_crc16;
        if (!write(&crc16)) {
            return (store_state = kStoreStateFailed), false;
        }
        if (NVM_commit() != 0) {
            return (store_state = kStoreStateFailed), false;
        }
        store_state = kStoreStateIdle;
        return true;
    }

    // 加载状态机：Idle → InProgress → Idle/Failed
    enum {
        kLoadStateIdle = 0,
        kLoadStateInProgress = 1,
        kLoadStateFailed = 2
    } load_state = kLoadStateIdle;
    size_t load_offset;
    size_t load_crc16;

    // 保存状态机：Idle → Preparing（第一遍统计长度）→ InProgress（真正写入）→ Idle/Failed
    enum {
        kStoreStateIdle = 0,
        kStoreStatePreparing = 1,
        kStoreStateInProgress = 2,
        kStoreStateFailed = 3
    } store_state = kStoreStateIdle;
    size_t store_offset;
    size_t store_crc16;
};
