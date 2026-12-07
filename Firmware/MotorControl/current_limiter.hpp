#ifndef __CURRENT_LIMITER_HPP
#define __CURRENT_LIMITER_HPP

// 电流上限的抽象接口。由热敏电阻限流器等实现：根据当前温度（或其它约束）
// 返回一个不超过 base_current_lim 的允许电流，从而在过温前逐步降额。
class CurrentLimiter {
public:
    virtual ~CurrentLimiter() = default;
    virtual float get_current_limit(float base_current_lim) const = 0;
};

#endif // __CURRENT_LIMITER_HPP
