#pragma once

#include <algorithm>
template <class T>
class Timer {
   public:
    void setTimeout(const T timeout) {
        timeout_ = timeout;
    }

    void setIncrement(const T increment) {
        increment_ = increment;
    }

    void start() {
        running_ = true;
    }

    void stop() {
        running_ = false;
    }

    // 定时器运行时才累加，即只有 start() 之后、stop() 之前 update() 才生效
    void update() {
        if (running_)
            timer_ = std::min<T>(timer_ + increment_, timeout_);
    }

    void reset() {
        timer_ = static_cast<T>(0);
    }

    bool expired() {
        return timer_ >= timeout_;
    }

   private:
    T timer_ = static_cast<T>(0);     // 当前计数值
    T timeout_ = static_cast<T>(0);   // 到期阈值
    T increment_ = static_cast<T>(0);  // 每次 update() 的增量
    bool running_ = false;            // 只有 running_ 为 true 时 update() 才累加
};
