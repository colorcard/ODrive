#ifndef __COMPONENT_HPP
#define __COMPONENT_HPP

#include <stdint.h>
#include <optional>
#include <variant>

class ComponentBase {
public:
    /**
     * @brief 执行本组件的更新动作。
     * 
     * 本函数在较低优先级的中断上下文中被调用，因此允许调用 CMSIS 函数。
     * 
     * @param timestamp: 本次更新对应的时间戳（单位 HCLK ticks）。
     */
    virtual void update(uint32_t timestamp) = 0;
};


template<typename T>
class InputPort;

/**
 * @brief 输出端口保存一个值，供连接其上的输入端口消费。
 * 
 * OutputPort 应在每轮控制环开始时被 reset()。这样连接其上的输入端口就不会拿到
 * 上一轮的旧值；更重要的是，当生产者因任何原因无法产出值时，消费端能够发现
 * （present() 返回 std::nullopt），而不是误用陈旧数据。
 * 
 * 除特别说明外，本类的成员函数不是线程安全的。
 */
template<typename T>
class OutputPort {
public:
    /**
     * @brief 用指定值初始化输出端口。
     * 
     * any() 依赖这个初始值才能正常工作；而 present() 和 previous()
     * 取不到这个初始化值（初始 age_ 为 2，不代表任何一轮迭代）。
     */
    OutputPort(T val) : content_(val) {}
    
    /**
     * @brief 更新本输出端口的底层值，并把年龄清零，标记为本轮的新数据。
     */
    void operator=(T value) {
        content_ = value;
        age_ = 0;
    }

    /**
     * @brief 把所含的值标记为过期。值不会被真正删除，仍可通过部分成员函数访问。
     */
    void reset() {
        // age_ 最终会溢出回 0，届时 present() 理论上可能返回一个非常旧的值；
        // 但真到那个时刻，电机早就因故障被 disarm 了。
        age_++;
    }

    /**
     * @brief 返回本轮控制环写入的值；若本轮尚未写入则返回 std::nullopt。
     */
    std::optional<T> present() {
        if (age_ == 0) {
            return content_;
        } else {
            return std::nullopt;
        }
    }

    /**
     * @brief 只返回恰好上一轮控制环写入的值。
     * 
     * 若上一轮没有写值，或该值本轮已被覆盖，则返回 std::nullopt。
     */
    std::optional<T> previous() {
        if (age_ == 1) {
            return content_;
        } else {
            return std::nullopt;
        }
    }

    /**
     * @brief 返回端口中的值，不关心它是什么时候写入的。
     * 
     * 若 T 的 load/store 操作是原子的，则本函数是线程安全的。
     */
    std::optional<T> any() {
        return content_;
    }
    
private:
    uint32_t age_ = 2; // 年龄，单位是控制环迭代次数；0 表示本轮已写入
    T content_;
};

/**
 * @brief 输入端口从所配置的数据源取值。
 * 
 * 数据源可以是：
 *  - 内部存储的值
 *  - 外部变量（用指针引用）
 *  - 外部 OutputPort（用指针引用）
 *  - 无（所有查询都返回 std::nullopt）
 * 
 * 除特别说明外，本类的成员函数不是线程安全的。
 */
template<typename T>
class InputPort {
public:
    void connect_to(OutputPort<T>* input_port) {
        content_ = input_port;
    }

    void connect_to(T* input_ptr) {
        content_ = input_ptr;
    }

    void disconnect() {
        content_ = (OutputPort<T>*)nullptr;
    }

    std::optional<T> present() {
        if (content_.index() == 2) {
            OutputPort<T>* ptr = std::get<2>(content_);
            return ptr ? ptr->present() : std::nullopt;
        } else if (content_.index() == 1) {
            T* ptr = std::get<1>(content_);
            return ptr ? std::make_optional(*ptr) : std::nullopt;
        } else {
            return std::get<0>(content_);
        }
    }

    // TODO: 或许可以让应用自行声明“允许本输入端口取上一轮的值”，
    // 这样就有了在同一轮内解决数据通路成环的通用办法。

    //std::optional<T> previous() {
    //    if (content_.index() == 2) {
    //        OutputPort<T>* ptr = std::get<2>(content_);
    //        return ptr ? ptr->previous() : std::nullopt;
    //    } else if (content_.index() == 1) {
    //        T* ptr = std::get<1>(content_);
    //        return ptr ? std::make_optional(*ptr) : std::nullopt;
    //    } else {
    //        return std::get<0>(content_);
    //    }
    //}

    std::optional<T> any() {
        if (content_.index() == 2) {
            OutputPort<T>* ptr = std::get<2>(content_);
            return ptr ? ptr->any() : std::nullopt;
        } else if (content_.index() == 1) {
            T* ptr = std::get<1>(content_);
            return ptr ? std::make_optional(*ptr) : std::nullopt;
        } else {
            return std::get<0>(content_);
        }
    }
    
private:
    std::variant<T, T*, OutputPort<T>*> content_;
};


#endif // __COMPONENT_HPP