# Motor Audio 与 SignalInjection

## 现有控制链与接入点

- `Firmware/Board/v3/board.cpp` 的 `ControlLoop_IRQHandler()` 先取相电流和母线采样，再执行 `ODrive::control_loop_cb()`，最后用 `Motor::pwm_update_cb()` 提交下一拍 PWM。v3 定时器基准为 168 MHz，周期计数为 3500，重复计数为 2，故控制周期为 125 µs，频率为 8 kHz。信号发生器使用固件的 `current_meas_period`。
- 普通闭环中，`Controller::update()` 提供转矩，`Motor::update()` 换算 Id/Iq 并处理电流矢量限幅和电压前馈，`FieldOrientedController` 消费给定。FOC 内的 Clarke、Park、电流 PI、电压圆限幅、反 Park 和 SVM 路径保持共用。
- `AxisState.MOTOR_AUDIO = 15` 由轴线程负责验证、连接控制端口、使能和清理，控制中断负责静止检查、波形生成和停止判据。仅在该轴处于音频状态时跳过该轴的运动控制器，改用 SignalInjection 的独立 dq 电流和电压给定。换相角和角速度仍来自同轴编码器，退出后恢复普通电流与电压给定源。
- `MotorControl/signal_injection.hpp` 提供统一的目标路由、波形相位、幅值包络、限幅和监测。轴端 `motor_audio.cpp` 管理一次会话，复用普通 FOC 和硬件保护。CMake 从 `odrive-interface.yaml` 生成 Fibre 类型、RPC 调用代码、设备端点和自描述接口。会话不写入 NVM。使用 Fibre 自描述接口发现属性，旧版硬编码端点号须按新固件重新生成。

电流注入使用绕组的电阻和电感前馈 `R·I + L·ΔI/Δt`。音频 PI 对误差做一阶滤波，以一半增益修正，保留未经滤波的保护和诊断反馈。PWM 分数计数在音频态跨周期累积，减少毫伏级指令的固定量化误差。普通运动状态继续使用原有电流 PI 和 PWM 取整。

## 使用条件

实机试验需先拆除桨叶和其他负载、固定电机，确认电源与电机的低限流设置、安全断电方式和正常校准。P0 只支持已校准的高电流型 PMSM、同轴增量编码器（至少 1024 CPR）、已知方向和有效位置估计。含已配置机械抱闸的轴不进入音频模式。音频注入可能产生残余转矩，即使 `Iq_ref = 0` 也要观察轴位移。

起放前先验证轴空闲、PWM 未使能和保护状态，再检查 100 ms 静止期。静止期的机械速度上限为 0.04 圈/秒。播放中速度超过 0.10 圈/秒，或相对进入状态时的计数位移超过约 0.005 圈，会立即撤销 PWM。启动过程中收到普通运动状态请求会取消播放。播放后回到空闲，新的运动命令从空闲重新下发。

| 参数 | 固件范围 |
| --- | --- |
| `frequency` | Id 电流目标为 20 Hz 至 `min(控制频率/16, 0.5 × 电流环带宽/(2π))`，带宽 1300 rad/s 时约 103.45 Hz。直接电压目标为 20 Hz 至 `min(控制频率/16, R/(2πL))`，X2212 台架为 500 Hz。Iq 高音区标准上限为 `min(控制频率/8, R/(2πL), 5 × 电流环带宽/(2π))`，台架为 1000 Hz。采用离散绕组前馈的低幅值 Iq 试验区可达该上限两倍，台架为 2000 Hz。所有路径都检查电压裕量 |
| `amplitude` | 请求峰值 0.01–0.20 A，负 Id 采用相同绝对上限。实时峰值同时受有效相电流限值的 25% 和电压裕量约束 |
| `duration` | 0.05–3.0 s，包含约 20 ms 的起振和衰减 |
| 可用电压 | 按保守估算 `Ipk × (R + 2πfL)` 与 FOC 圆限幅的 50% 比较，起放时超出则拒绝使能，运行中母线下降时降额 |

### 四个目标

| 目标参数 | 注入点与峰值范围 | 监测 |
| --- | --- | --- |
| 0 `ID_CURRENT` | Id 电流给定，0.01–0.20 A | Iq 异常与 Id 跟踪 |
| 1 `IQ_CURRENT` | Iq 电流给定，0.01–0.06 A。超过常规电流频率上限时只允许 0.01–0.025 A。超过 `2 × 电流环带宽/(2π)` 时峰值再降至 0.020 A，该上限同样适用于离散绕组前馈音区 | Id 异常、Iq 跟踪和原始 Iq 峰值。高音区另有 0.30 A 瞬时电流矢量上限，受有效限流约束。Iq 注入会直接激励转矩 |
| 2 `VD_VOLTAGE` | Vd 电压，0.001–0.020 V | 注入轴原始峰值和电流矢量 RMS 上限 0.20 A，随有效电流降额 |
| 3 `VQ_VOLTAGE` | Vq 电压，0.001–0.010 V | 注入轴原始峰值和电流矢量 RMS 上限 0.12 A，随有效电流降额。Vq 注入会产生转矩电流 |

直接电压模式令注入轴的 PI 环退出调节，正交轴仍闭环保持零电流。注入电压和正交轴 PI 输出合成后，共同通过现有 FOC 电压圆限幅，再执行反 Park 和 SVM。提交本拍 PWM 前，独立检查注入轴的原始峰值、约 4 ms 的矢量均方和原始矢量峰值。原始矢量峰值上限取 0.30 A 与有效相电流限值的较小者。这个上限允许先前观察到的正交轴偶发尖峰由瞬时与持续保护分别判断。电流目标中，约 8 ms 的平方误差监测也能识别交变越限。四个目标共用对静止、速度、位移、编码器、温度和看门狗的检查。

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

`audio.start_injection(0, 80.0, 0.05, 0.20)` 与上述调用等价。参数顺序为目标、频率（Hz）、峰值（按目标为 A 或 V）和持续时间（s）。`target` 和 `injection_setpoint` 用于读回当前目标和信号值。

| 字段 | 含义 |
| --- | --- |
| `status` | 0 空闲，1 已排队，2 检查静止，3 待使能，4 播放，5 淡出，6 完成，7 停止，8 故障 |
| `request_error`、`error` | 请求拒绝原因与已接受会话的终止故障分别记录。枚举见 YAML |
| `stop_reason` | 0 无，1 定时结束，2 用户停止，3 外部轴状态切换，4 故障 |
| `maximum_frequency`、`maximum_iq_frequency`、`maximum_voltage_frequency` | Id、Iq 和电压目标各自的频率上限 |
| `actual_frequency`、`actual_amplitude`、`phase` | 播放频率、当前包络峰值及相位 |
| `Id_setpoint`、`Iq_setpoint`、`Id_measured`、`Iq_measured`、`Vd`、`Vq` | 电流给定、原始反馈和限幅后的 dq 电压指令，会话结束后保留最后一拍反馈供诊断 |
| `feedback_valid`、`shaft_velocity` | 会话是否捕获过 FOC 样本和最近轴速度，单位圈/秒 |
| `current_limited`、`voltage_limited`、`voltage_saturated` | 电流预算降额、电压预算降额、实际 FOC 调制圆限幅 |
| `max_update_ticks` | 会话内音频更新耗时的最大 168 MHz 定时器计数，包括音频保护与发生器，另用原有 TaskTimer 观察整个控制回调和 PWM 回调 |
| `trace_samples` | 复用设备示波器 RAM，保存最近一次会话最多 682 行原始控制环数据。轴空闲后依次读 `odrv0.oscilloscope.get_val(6 * row + column)`。六列依次为注入给定、Id、Iq、限幅后 Vd、Vq、相位。后续会话会覆盖共享缓冲区 |

```bash
~/.venvs/odrive/bin/python -P tools/motor_audio.py --serial-number YOUR_SERIAL --confirm-bench single
~/.venvs/odrive/bin/python -P tools/motor_audio.py --serial-number YOUR_SERIAL --confirm-bench loud
~/.venvs/odrive/bin/python -P tools/motor_audio.py --serial-number YOUR_SERIAL --confirm-bench sequence
~/.venvs/odrive/bin/python -P tools/motor_audio.py --serial-number YOUR_SERIAL --confirm-bench bright
~/.venvs/odrive/bin/python -P tools/motor_audio.py --serial-number YOUR_SERIAL --confirm-bench treble
~/.venvs/odrive/bin/python -P tools/motor_audio.py --serial-number YOUR_SERIAL --confirm-bench treble-up
~/.venvs/odrive/bin/python -P tools/motor_audio.py --serial-number YOUR_SERIAL --confirm-bench treble-octave
```

`-P` 让 Python 使用虚拟环境里的 ODrive 包，避免被仓库内同名包遮蔽。示例不会校准或清除设备错误。`sequence` 逐音符播放低八度《欢乐颂》开头四小节。每个音符结束后撤销 PWM，再经过下一次静止检查。音符定时和波形由固件生成，间隙受 Fibre 往返和静止资格检查影响。

`bright` 用带绕组电压前馈的 q 轴电流注入，把同一段移高两个八度至约 262–392 Hz，峰值给定 0.020 A，并稍放慢节奏。q 轴电流 PI 仍闭环工作，PWM 载波频率保持原值。

`treble` 使用相同的低电流给定和节奏，把 `bright` 再移高一个八度至约 523–784 Hz。该频段依靠绕组前馈提供音频电压，继续运行电流 PI 和原有保护。

`treble-up` 再移高四个半音至约 659–988 Hz。8 kHz 控制环在最高音仍每周期运行约 8.1 次。播放峰值继续使用 0.020 A，并保留 0.30 A 瞬时 dq 电流矢量门限。

`treble-octave` 将 `treble-up` 的频率精确乘二至约 1319–1976 Hz，峰值给定为 0.010 A。该试验频段以每拍保持电压的离散 RL 模型计算前馈，最高音约为每周期 4.05 拍。系数只在轴线程准备时计算，电流 PI、逐拍电流保护及 PWM 载波继续运行。

`loud` 在相同离散绕组前馈音区播放 1760 Hz、0.020 A 峰值的 0.22 s 单音。该预设使用完整的静止检查、电流跟踪和原始 dq 瞬时保护。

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

### X2212 台架 Id 验证

12 V、2 A 电源限流，固件相电流限值 1 A，使用 `v3.6-56V` 的 `127fb2e4` 编译镜像。以 80 Hz、0.05 A 注入 0.20 s，采集 682 行 8 kHz 原始数据。稳态基波拟合得到 Id 0.0467 A、Iq 0.0017 A。Id 的残余 RMS 为 0.0461 A，原始最大绝对值仍达到 0.263 A。0.01 A 对照的残余 RMS 为 0.0426 A，支持当前台架存在与注入幅值关系较弱的测量或桥臂波动。0.263 A 尖峰相邻两拍读数为 0.065 A 与 0.080 A。按理想 RL 模型估计，尖峰上升需要约 45 mV，邻近 FOC 电压指令仅约 4–5 mV。现有数据无法区分采样链误差和实际开关纹波，需用独立电流探头确认。

《欢乐颂》开头四小节共 15 个音符，频率为 65.406–97.999 Hz，峰值给定 0.05 A。每音符均定时结束，最大音频更新耗时 8.86 µs。播放前后编码器计数均为 1，FET 温度为 27.23 → 27.36 °C。结束后两轴断使能，板卡、轴、电机、编码器、控制器错误均为零。此次验证覆盖电气执行，未采集声压或实际声音。

### 高音区旋律实测

直接 Vq 试验在 6、3 和 1.5 mV 下分别触发了原始电流保护，返回音频错误 `0x0d`、轴错误 `0x40` 和电机错误 `0x1000`。6 mV 试验的 Iq 原始读数为 0.12017 A，3 mV 试验为 0.13203 A。两次均超过 0.12 A 的原始 Iq 上限，位置未检测到变化。

改用镜像 `6f27ea4d` 的高音区 Iq 后，以 0.020 A 峰值验证 C4（261.624 Hz）和 G4（391.996 Hz）。8 kHz 反馈中的对应 Iq 基波分别为 0.0250 A 和 0.0220 A。随后 `bright` 完成 15 个音符。播放前后编码器计数均为 0，FET 温度为 27.41 → 27.54 °C。最大音频更新耗时 9.21 µs，两轴断使能且全部错误位为零。声学清晰度仍需听感或录音验证。

镜像 `f56b49a9` 实测读回 Iq 频率上限为 800 Hz。以 0.020 A 峰值交替播放 523.248 Hz 和 783.992 Hz，各两次、每次 0.48 s，均定时退出。最后一次 783.992 Hz 的 8 kHz 电流反馈中，Iq 基波峰值为 0.0220 A。MacBook Pro 麦克风录音中，两次 784 Hz 在目标附近相对各自的播放前背景分别高约 0.6 dB 和 11.2 dB。523 Hz 的两次记录分别约为 −7.5 dB 和 +2.5 dB。

`treble` 试播完成了 14 个音符，第 15 个音因瞬时 dq 电流矢量为 0.325 A，超过 0.30 A 门限，以音频错误 `0x0d` 停止。以 0.015 A 峰值复试时，首音再次触发该保护，瞬时 dq 矢量为 0.333 A，主要来自 Id。两轴最终均空闲且断使能，板卡与轴级错误位为零，播放前后编码器计数均为 −8。旋律录音中，可比较的 13 个音符只有 3 个在五个预期频率中以目标音为最强。当前台架已验证高音区电气输出，声学旋律及整段播放的稳定性仍待验证。

镜像 `00cd22d5` 在 0.020 A 峰值下交替播放 880 Hz 和 987.77 Hz，各两次、每次 0.28 s，均正常结束。987.77 Hz 的 Iq 基波峰值实测为 0.0185 A，最后一次对应录音的目标频段比相邻播放前背景高 11.7 dB。`treble-up` 的前 9 音完成，第 10 音在 659.251 Hz 遇到 0.304 A 原始 dq 电流矢量，以音频错误 `0x0d` 退出。两轴回空闲且断使能，板卡与轴级错误均为零。

镜像 `f5de2731` 在 0.010 A 峰值下完成三个 0.18 s 单音（1975.54、1661.22、1975.54 Hz）。最后一音的 Iq 基波峰值为 0.0111 A，682 行示波记录的最大 dq 矢量为 0.218 A。随后 `treble-octave` 在 1318.50–1975.54 Hz 完成全部 15 音。单拍音频更新最大为 1500 个定时器计数（约 8.93 µs）。播放前后编码器计数均为 0，FET 温度为 27.59 → 27.69 °C。两轴回空闲且断使能，板卡、轴级和音频错误均为零。MacBook Pro 麦克风捕捉到部分音符的目标频段高于背景，例如整曲第 4 音的 1975.5 Hz 高约 8.7 dB。录音中 14 个可比较音符有 2 个以目标频率为五个候选中最强，声学辨识度依然受背景影响。

使用同一镜像，以 0.010 A 峰值对 1318.5、1480、1661.22、1760 和 1975.54 Hz 各测三次，单音 0.22 s，全部正常结束。麦克风记录用于同时比较基频和 2637–3951 Hz 的二次谐波。在 1760 Hz 附近复测 1720、1760 和 1800 Hz，并穿插 1318.5 Hz 对照。1760 Hz 的七次单音均正常结束，其中六次的目标频段高于同长度的相邻播放前背景，中位差 4.3 dB。1760 Hz 是本次台架优先使用的单音频点。二次谐波有时可测，但未在同一频点稳定高于相邻频带及播放前背景。

复测在第 15 次单音（1800 Hz）出现 0.310 A 瞬时 dq 矢量，以音频错误 `0x0d` 停止。两轴均回到空闲且断使能，编码器计数前后均为 0，板卡与轴级错误均为零。直接 Iq 注入仍受 2000 Hz 上限约束。若要直接注入约 3951 Hz，8 kHz 的控制周期每个音频周期只有约两拍，需要重新验证采样与调制架构。

镜像 `38ac7483` 在同一安装和麦克风位置，用 1760 Hz 的 0.010 A 与 0.020 A 峰值做了两轮交错测试。每轮八音，每档四音，单音 0.28 s，全部正常结束。两档最后一次分别采集 682 个 8 kHz 原始样本，Iq 基波峰值为 0.00837 A 与 0.01673 A，原始 dq 矢量最大分别为 0.255 A 与 0.233 A。以相同长度的稳态窗口计算 1760 ± 5 Hz 的录音电平，0.020 A 档的中位电平两轮分别增加 5.6 dB 和 2.2 dB。该结果是当前麦克风位置的相对频带电平，受背景声影响。`loud` 命令实测正常结束。两轴空闲且断使能，编码器计数维持 1，板卡、轴级和音频错误均为零。

## 开源实现对照

VESC 的 `init_audio_state` 复位通道与相位，默认使用短正弦表并关闭音频。`mcpwm_foc_beep` 是另一条路径，它先停 PWM、临时替换 HFI 和采样配置，用阻塞延时控制蜂鸣时长，最后恢复配置。`mcpwm_foc_play_tone` 设置通道频率和电压，必要时以零 Id/Iq 启动电流控制。`mcpwm_foc_stop_audio` 关闭混音，可选复位状态。`mcpwm_foc_set_audio_sample_table` 替换表和长度并重置该通道相位。`mcpwm_foc_play_audio_samples` 提交有空位的 int8 双缓冲槽。 [VESC 启动和音频接口](https://github.com/vedderb/bldc/blob/4f42b961f5394781e1c2f188c684c4102e1a27b9/motor/mcpwm_foc.c#L2107)

`control_current` 的 `MC_AUDIO_TABLE` 按 `表长 × 频率 × dt` 累加相位并混合启用的通道。`MC_AUDIO_SAMPLED` 按 `输入采样率 × dt` 推进读位置，按当前槽消费 int8 数据，耗尽后切换缓冲。两路最终都在反 Park 之后沿 q 轴投影加电压，再做调制矢量限幅。音频状态、缓冲与最终限幅的位置值得借鉴。ODrive 保持轴状态互斥，在 dq 电压合成后统一限幅，而且电压目标另有逐拍原始电流保护。 [VESC FOC 中的两条播放路径](https://github.com/vedderb/bldc/blob/4f42b961f5394781e1c2f188c684c4102e1a27b9/motor/mcpwm_foc.c#L4735)

- **tone-player** 用 Arduino 非阻塞循环调度音符和 RTTTL。BLDC 端在开环下直接调用相电压接口，方波切换电压，正弦路径摆动电角度。它适合作曲和节奏层参考。 [tone-player](https://github.com/owennewo/tone-player/tree/1fb0d1e14746e05f99cfe7101220f9c8750b2707)
- **SimpleFOC 社区项目** 用 PC 单声道重采样、USB/CAN 环形缓冲和 50 kHz FOC 的 Iq 注入。作者使用直流偏置让电机慢转，并用安装面传声。报告的响度属于其电机与安装条件，和本台架的静止、低电流约束不能直接换算。 [SimpleFOC 帖文](https://community.simplefoc.com/t/music-on-a-bldc-motor/8242)
- **AM32** 的启动音调度换相状态、PWM 预分频、重装值和占空比，通过阻塞延时发声，再把桥臂和定时器恢复。可借鉴音符、休止和清理的职责分离。ODrive 控制周期保持 8 kHz。 [AM32 sounds.c](https://github.com/am32-firmware/AM32/blob/e4c5c23c25695554fc917db217d77ac633ad6d60/Src/sounds.c)

VESC 所读文件标注 GPL-3.0-or-later，AM32 标注 GPL-3.0，tone-player 为 MIT。社区帖作为实验报告引用。本仓库为 MIT，以上项目用于分析和设计对照，代码独立实现。

## 后续对照实验

第一阶段在台架验证 Id 注入，Iq、Vd、Vq 先在主机测试中验证路由、幅值和故障。下一阶段以固定安装、麦克风距离和相同频点，每种目标从低幅值开始。用实际基波电流相当的条件比较声压和频率响应，记录原始 dq 电流、跟踪误差、编码器位移或外置转矩传感器读数，以及板载 FET 与电机绕组温度。没有外置转矩计时，Iq 和轴位移仅是扰动指标。未接电机温度传感器时，板载反馈无法测到绕组温度。

后续可在同一个轴状态中加入固定容量音符队列。PCM 路径在通信侧实现有界批量写入和环形缓冲，实时侧按采样相位消费，诊断欠载、重采样和幅值归一化。所有信号仍经统一目标路由及保护。
