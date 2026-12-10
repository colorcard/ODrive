# Motor Audio Mode P0

## 现有控制链与接入点

- `Firmware/Board/v3/board.cpp` 的 `ControlLoop_IRQHandler()` 先取相电流和母线采样，再执行 `ODrive::control_loop_cb()`，最后用 `Motor::pwm_update_cb()` 提交下一拍 PWM。v3 定时器基准为 168 MHz，周期计数为 3500，重复计数为 2，故控制周期为 125 µs，频率为 8 kHz。信号发生器使用固件的 `current_meas_period`。
- 普通闭环中，`Controller::update()` 提供转矩，`Motor::update()` 换算 Id/Iq 并处理电流矢量限幅和电压前馈，`FieldOrientedController` 消费给定。FOC 内的 Clarke、Park、电流 PI、电压圆限幅、反 Park 和 SVM 路径保持共用。
- P0 增加 `AxisState.MOTOR_AUDIO = 15`。轴线程负责验证、连接控制端口、使能和清理，控制中断负责静止检查、波形生成和停止判据。仅在该轴处于音频状态时跳过该轴的运动控制器，改用独立的 `{Id, 0}` 与零电压前馈。换相角和角速度仍来自同轴编码器，退出后恢复普通电流与电压给定源。
- `MotorControl/motor_audio_signal.hpp` 实现相位、包络、幅值上限和电流监测，`motor_audio.cpp` 接入轴状态机和保护。CMake 从 `odrive-interface.yaml` 生成 Fibre 类型、RPC 调用代码、设备端点和自描述接口。本功能没有增加 NVM 字段。使用 Fibre 自描述接口发现属性，旧版硬编码端点号须按新固件重新生成。

## 使用条件

实机试验需先拆除桨叶和其他负载、固定电机，确认电源与电机的低限流设置、安全断电方式和正常校准。P0 只支持已校准的高电流型 PMSM、同轴增量编码器（至少 1024 CPR）、已知方向和有效位置估计。含已配置机械抱闸的轴不进入音频模式。音频注入可能产生残余转矩，即使 `Iq_ref = 0` 也要观察轴位移。

起放前先验证轴空闲、PWM 未使能和保护状态，再检查 100 ms 静止期。静止期的机械速度上限为 0.04 圈/秒。播放中速度超过 0.10 圈/秒，或相对进入状态时的计数位移超过约 0.005 圈，会立即撤销 PWM。启动过程中收到普通运动状态请求会取消播放。播放后回到空闲，新的运动命令从空闲重新下发。

| 参数 | 固件范围 |
| --- | --- |
| `frequency` | 20 Hz 至 `min(控制频率/16, 0.5 × 电流环带宽/(2π))`，还需电压裕量足够。带宽 1300 rad/s 时约 103.45 Hz |
| `amplitude` | 请求峰值 0.01–0.20 A，负 Id 采用相同绝对上限。实时峰值同时受有效相电流限值的 25% 和电压裕量约束 |
| `duration` | 0.05–3.0 s，包含约 20 ms 的起振和衰减 |
| 可用电压 | 按保守估算 `Ipk × (R + 2πfL)` 与 FOC 圆限幅的 50% 比较，起放时超出则拒绝使能，运行中母线下降时降额 |

如果有效相电流或电压只允许不足 0.01 A 的峰值，音频模式退出。过温、驱动故障、母线和硬件电流保护仍由原有代码处理。音频同时检查未经遥测低通的电流，监测异常 Iq、电流跟踪、PWM 电压饱和和反馈丢失。严重情况当拍停止。连续约 5 ms 的跟踪异常或饱和会触发退出。看门狗沿用轴设置，启用时超时照常关断。音频模式本身只在开始资格检查时初始化一次看门狗计数。

## Fibre API

调用的是 RAM 内的一次性参数。设备重启后由固件默认状态启动，不会恢复音频。启动 RPC 返回接受结果，实际使能需等待静止确认。

```python
audio = odrv0.axis0.motor_audio

# 仅在已确认实机测试条件时执行
if not audio.start(80.0, 0.05, 0.20):
    raise RuntimeError(int(audio.request_error))

print(audio.status, audio.is_playing, audio.elapsed_time, audio.stop_reason)
# 提前退出可调用 audio.stop()，之后轮询直到轴回到 IDLE
```

| 字段 | 含义 |
| --- | --- |
| `status` | 0 空闲，1 已排队，2 检查静止，3 待使能，4 播放，5 淡出，6 完成，7 停止，8 故障 |
| `request_error`、`error` | 请求拒绝原因与已接受会话的终止故障分别记录。枚举见 YAML |
| `stop_reason` | 0 无，1 定时结束，2 用户停止，3 外部轴状态切换，4 故障 |
| `maximum_frequency`、`actual_frequency`、`actual_amplitude`、`phase` | 频率时序上限、播放频率、当前包络峰值及相位，单位 Hz、Hz、A、rad |
| `Id_setpoint`、`Id_measured`、`Iq_measured`、`Vd`、`Vq` | 当前注入给定和最近的 FOC 反馈，电流 A，限幅后 dq 电压 V。会话终止后保留最后一拍反馈供诊断 |
| `feedback_valid`、`shaft_velocity` | 会话是否捕获过 FOC 样本和最近轴速度，单位圈/秒 |
| `current_limited`、`voltage_limited`、`voltage_saturated` | 电流预算降额、电压预算降额、实际 FOC 调制圆限幅 |
| `max_update_ticks` | 会话内音频更新耗时的最大 168 MHz 定时器计数，包括音频保护与发生器，另用原有 TaskTimer 观察整个控制回调和 PWM 回调 |

```bash
~/.venvs/odrive/bin/python tools/motor_audio.py --serial-number YOUR_SERIAL --confirm-bench single
~/.venvs/odrive/bin/python tools/motor_audio.py --serial-number YOUR_SERIAL --confirm-bench sequence
```

示例不会校准或清除设备错误。序列在主机端逐音符发起 P0，休止时退出到空闲。音符定时与波形由固件生成，音符间隙受 Fibre 往返和静止资格检查影响。

## 本地验证

```bash
cmake --build Firmware/build --parallel 8
c++ -std=c++17 -O2 -Wno-deprecated-declarations -Wno-register -Wno-attributes \
  -IFirmware -IFirmware/build -IFirmware/doctest -IFirmware/fibre-cpp/include \
  -IFirmware/MotorControl -IFirmware/Tests/host_board \
  Firmware/Tests/test_*.cpp Firmware/MotorControl/{foc,utils}.cpp \
  -o /tmp/odrive-motor-audio-tests
/tmp/odrive-motor-audio-tests
python3 -B tools/motor_audio.py --help
```

主机测试使用实际信号发生器和音频轴适配代码，通过模拟的 8 kHz 中断检查波形、相位、限值、状态互斥、淡出、故障停机和反馈处理。测试中的正弦函数由主机数学库提供，固件链接仓库现有的 `our_arm_sin_f32` 查表实现。整机回归需比较音频分支和基线在台架上的位置、速度与转矩模式，并对照 `task_times.control_loop_checks`、`task_times.dc_calib_wait` 和每轴 `task_times.pwm_update`，检查 deadline 错误。将 `max_update_ticks / 168` 换算为 µs，和每拍 125 µs 的预算一起记录。

硬件上的声音、残余转矩、可用频带、热响应与最坏控制耗时尚未验证。未接电机温度传感器时，板载温度反馈无法测到绕组温度。后续 P1 可保留同一个轴状态和限制器，把信号发生器扩展为固定容量音符队列。P2 可在 Fibre 侧实现有界批量写入和环形缓冲区，由实时侧消费并做重采样、欠载停机和幅值归一化。
