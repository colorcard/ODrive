# AGENTS.md

> 本文件面向在本仓库工作的 AI/开发者，记录目标硬件、烧录与配置基线、已知风险，以及不应擅自执行的操作。
>
> 最后更新：2026-12-10。硬件参数来自公开资料和本地资料；标有“待实测”的项目必须在实机上确认。

---

## 1. 项目与目标硬件

本仓库是 **ODrive v3.x 经典固件**（上游 `odriverobotics/ODrive`，当前检出约 `fw-v0.5.6`）。本地还包含：

- `hardware/`：整理后的板卡原理图、数据手册、厂商固件和教程索引
- `GUI/`：现代 Web GUI（v0.5.x/0.6.x），启动 `GUI/start.sh`，默认 <http://127.0.0.1:5001/>
- `report/`：中文固件分析、仿真计划与阅读指南（`.tex` 源文件和编译 PDF）
- `analysis/`：上游模型/分析脚本（不包含报告源文件）
- `output/`：本地测试日志、配置备份和工作文件

目标硬件如下。

| 部件 | 型号 | 关键参数 |
|---|---|---|
| 驱动板 | **MKS ODrive V3.6 56V** | STM32F405RGT6，双轴，12–56 V 输入；厂商标称 60 A 工作 / 120 A 峰值（实际受散热和母排限制）；DRV8301 栅极驱动；500 µΩ 采样电阻；USB / UART / CAN / STEP-DIR / PWM；支持 TLE5012B、AS5047、AMT10 等编码器 |
| 电机 | **SUNNYSKY X2212 KV980 II** | 12N14P → **7 对极**；KV 980；相电阻约 133 mΩ；2–4S（7.4–16.8 V）；官方 X2212-II 表列最大连续电流 **15 A/30 s**、300 W；轴径 3.175 mm；安装孔 16 × 19 mm，4 × M3 |
| 编码器 | **MKS FocEncoder** | TLE5012B（ABZ 版本，通常对应 E1000）；**ABZ 增量接口**（不是 SPI）；5 V / 14 mA；标称 4096 steps/rev；配 6 × 2.5 mm 径向磁铁；四孔中心距 24.042 mm |
| 电源 | 可调稳压电源，当前 12 V / 0.8 A | 0.8 A 仅适合待机、USB 通信和编码器检查；电机校准建议 2 A，闭环动态测试建议 3–5 A |
| 制动电阻 | **2 Ω / 50 W** | 本台架已确认接在 AUX，2026-12-08 已启用并重启读回，配置见 §9.2 |

> 若实际板子是 **MKS ODrive_S 单轴版**，只使用 `axis0`，其余流程相同；若是双轴 MKS ODrive V3.6，则 `axis1` 按同样方式配置。

### 1.1 由参数直接得到的配置值

```text
pole_pairs      = 14 / 2 = 7
torque_constant = 8.27 / 980 ≈ 0.008439 N·m/A
encoder mode    = ENCODER_MODE_INCREMENTAL
encoder CPR     = 16384（待用 shadow_count 实测确认，见 §5.3）
```

`torque_constant` 只是按 KV 估算的近似值；最终以电机实测转矩为准。

---

## 2. 先读：关键风险

1. **不要给 X2212 通 56 V。** 电机额定 2–4S，最高约 16.8 V。56 V 板只是“支持”到 56 V，不代表电机能承受。
2. **56 V 板的默认过压保护是 59.9 V。** 用 12 V 电源时必须把 `dc_bus_overvoltage_trip_level` 降到约 15 V；用 4S 电池时降到约 18 V。否则回馈能量可能先损坏电源/电机，再触发保护。
3. **编码器孔距不匹配。** MKS FocEncoder 是 24.042 mm 四孔；SUNNYSKY X2212 的 16 × 19 mm 四孔是**定子底座安装孔**，不是编码器后盖孔，标准版后端也不一定有伸出轴。不能直接拧，需要自制/3D 打印支架和磁铁座，并保证磁铁与芯片同轴、间距约 1 mm。
4. **编码器是 ABZ，不是 SPI。** 不要配置 `ENCODER_MODE_SPI_ABS_AMS`。MKS FocEncoder 虽然用 TLE5012B，但板上只引出 5V/A/B/Z/GND。
5. **固件板型必须与 OTP/硬件一致。** `CONFIG_BOARD_VERSION` 写错会在 `system_init()` 的板型校验里死循环，表现是“烧完不启动/USB 连不上”，不是驱动问题。
6. **当前空载低速默认配置已实测（2026-12-08）。** 参数和双向往返结果见 **§9.2**；`current_lim=1.0A` 仅适用于空载/轻载，带载需重新评估。
7. **速度模式不是已确认配置。** 位置模式 + 梯形轨迹已验证 2 turn/s；速度模式沿用位置模式的 `vel_gain`/积分时，目标贴近 `vel_limit` 会因积分饱和超调触发 `OVERSPEED`。事件记录和正确做法见 **§9.3**。

---

## 3. 接线

### 3.1 电机

- X2212 三根相线接 ODrive **M0** 的 U/V/W，线序任意。
- 若需反转方向，任意对调两根相线；**对调后必须重新做编码器偏置校准**。
- 不要用鳄鱼夹临时接相线，接触电阻会影响相电阻/电感辨识。

### 3.2 编码器

MKS FocEncoder 排线丝印顺序：

```text
5V  A  B  Z  GND
```

直接插 ODrive 的 **J4（M0 编码器口）**。注意：

- 编码器是 **5 V** 供电，不要接到 3.3 V。
- ODrive v3.3 及以上编码器输入为 3.3 V 输出、5 V 容忍；MKS 的 5 V 推挽输出可以直接接。
- **不要带电插拔**编码器或电机。
- 编码器线尽量远离电机相线；必要时用屏蔽线/双绞线，屏蔽层单端接地。
- Z 相可选。首次调试建议先不启用 index，确认 A/B 正常后再决定是否使用 Z。

### 3.3 电源与制动电阻

- 12 V 接 DC 输入，注意极性；上电瞬间电容充电打火属于正常现象。
- ODrive 的 USB **不供电**，只插 USB 不会启动，必须接 DC 电源。
- 本台架的 2 Ω / 50 W 制动电阻已接 AUX。恢复 §9.2 的默认配置前先确认接线；拆除电阻后应关闭制动功能，并按电源可吸收的回馈电流设置保护值。
- 首次上电建议先不接电机，只验证 `vbus_voltage` 和 USB 通信；再接电机做校准。

### 3.4 当前 12 V / 0.8 A 电源的分阶段策略

当前电源限流 0.8 A，不要直接套用 10 A `current_lim` 做动态测试。建议分三阶段：

| 阶段 | 电源限流 | 配置 | 目的 |
|---|---|---|---|
| A. 待机/编码器 | 0.8 A | 不接电机，或电机不使能 | 验证 boot、USB、`vbus_voltage`、`shadow_count` |
| B. 低电流校准 | 2 A（至少 1.5 A） | `calibration_current = 2.0`，`current_lim = 5.0`，`vel_limit = 1.0` | 电机参数辨识 + 编码器偏置校准 |
| C. 空载闭环 | 3–5 A | `current_lim = 5.0`，`vel_limit = 1–2` | 低速位置/速度闭环，观察母线跌落和温升 |

说明：

- ODrive 的 `current_lim` / `calibration_current` 是**电机相电流**，不是 12 V 电源电流。静止时铜耗约为 `1.5 × I² × R`；X2212 的 `R ≈ 0.133 Ω`：
  - 2 A 相电流 ≈ 0.8 W 铜耗，12 V 母线约 0.07 A；
  - 5 A 相电流 ≈ 5 W 铜耗，12 V 母线约 0.42 A；
  - 10 A 相电流 ≈ 20 W 铜耗，12 V 母线约 1.7 A，已经超过 0.8 A 限流。
- 因此 0.8 A 很可能够做 **2 A 的低电流校准**，但不够做 10 A 的动态闭环。
- 校准/闭环时观察电源是否进入 **CC（恒流）** 模式；若 `vbus_voltage` 明显跌落或触发 `DC_BUS_UNDER_VOLTAGE`，说明电源限流，先把电源限流提高，而不是继续加大 `current_lim`。
- 若电源在 0.8 A 下连上电都困难（电容充电进入 CC），可临时把限流提高到 2 A，等 `vbus_voltage` 稳定后再降回 0.8 A；不要反复热插拔。
- 动态测试阶段建议直接用 12 V / 3–5 A 电源；0.8 A 只作为安全限流，不作为性能测试条件。

---

## 4. 烧录

### 4.1 推荐：预编译固件 + `legacy-dfu`

MKS 克隆板优先用厂商固件，路径：

```text
hardware/vendor-firmware/v3.6-56V/ODriveFirmware_v3.6-56V.elf
```

官方 v0.5.6 对应文件：

```text
https://github.com/odriverobotics/ODrive/releases/download/fw-v0.5.6/ODriveFirmware_v3.6-56V.elf
```

安装上位机（macOS arm64 可用）：

```bash
python3 -m venv ~/.venvs/odrive
source ~/.venvs/odrive/bin/activate
pip install --upgrade pip
pip install odrive==0.6.11.post1

odrivetool --version
```

> 不要直接运行仓库里的 `tools/odrivetool`。当前 checkout 的
> `tools/odrive/pyfibre/fibre/libfibre-macos-x86.dylib` 是 Git LFS 指针（131 字节），
> 没有真正的库文件。用 pip 安装的 0.6.11 自带 macOS arm64 库。

烧录前尽量备份配置：

```bash
odrivetool backup-config ~/odrive_backup.json
```

烧录：

```bash
odrivetool legacy-dfu \
  "/Users/colorcard/ODrive/hardware/vendor-firmware/v3.6-56V/ODriveFirmware_v3.6-56V.elf"
```

或：

```bash
odrivetool legacy-dfu ODriveFirmware_v3.6-56V.elf
```

注意：

- v3.x 必须用 **`legacy-dfu`**，不要用新版 `odrivetool dfu`。
- `legacy-dfu` 默认擦除整片 Flash（含 NVM 配置），烧完需要重新配置。
- 若工具不能自动进入 DFU：把板上 `DFU/RUN` 拨到 `DFU`，重新上电；没有拨码时把 `GPIO6` 短接 `GND` 再上电。烧完拨回 `RUN` 并重新上电。
- macOS 一般不需要 `sudo`；若遇到 USB 权限错误再排查。

### 4.2 本地 CMake 构建

**工具链要求：ARM GNU Toolchain 13.3.rel1。**
本机现有的 15.3.1 会在 `Firmware/fibre-cpp/legacy_protocol.cpp:499` 的 `operator<<` 重载解析处失败；不要用 15.3 编译本仓库。

本地固件构建入口是 `Firmware/CMakeLists.txt`，使用 CMake 3.21+、Ninja
和 Python 3 的 `PyYAML`、`Jinja2`、`jsonschema`。Tup 构建体系已从仓库移除，
CMake 是唯一构建入口。在仓库根目录配置并构建。

```bash
cmake -S Firmware -B Firmware/build -G Ninja \
  -DARM_COMPILER_PATH="$HOME/toolchains/arm-gnu-toolchain-13.3.rel1-darwin-arm64-arm-none-eabi/bin" \
  -DCONFIG_BOARD_VERSION=v3.6-56V \
  -DCMAKE_BUILD_TYPE=Release -DCONFIG_STRICT=ON
cmake --build Firmware/build --parallel 8
```

CMake 将 Fibre 接口头文件和固件版本写入 `Firmware/build/autogen/`。
首次配置后，VS Code 的默认 `build` 任务直接构建 `Firmware/build/`，
IntelliSense 读取其中的 `compile_commands.json`。

构建产物

```text
Firmware/build/ODriveFirmware.elf
Firmware/build/ODriveFirmware.hex
Firmware/build/ODriveFirmware.bin
Firmware/build/ODriveFirmware.map
```

本机已用 ARM GCC 13.3.1 和 `--clean-first` 完成 `v3.6-56V` 的 Release 构建。
BIN 为 378460 字节。链接器报告了 newlib 系统调用桩和 RWX 段警告，构建成功。
这次验证覆盖本地编译和产物生成。

2026-12-10 又用 CMake/Ninja 复跑了九种 v3.x 目标矩阵：
`v3.6-56V` 的 text/data/bss 为 375084 / 3316 / 143624 B；
`CONFIG_STRICT=ON` 与普通构建的 BIN 相同（SHA-256 前 16 位
`e14f81355e8319bc`）。各板版数值详见
`report/odrive_firmware_analysis.tex` §9.1。

烧录：

```bash
odrivetool legacy-dfu /Users/colorcard/ODrive/Firmware/build/ODriveFirmware.elf
```

> 不要用 `make dfu`：该目标硬编码调用 `python`，并使用仓库里带 LFS 指针的 `tools/odrivetool`。直接手动执行上面的 `legacy-dfu` 更可靠。

### 4.3 ST-Link 兜底

DFU 进不去或板子变砖时，接 J2 的 `GND`、`SWD`、`SWC`：

```bash
openocd -f interface/stlink.cfg -f target/stm32f4x.cfg \
  -c init -c "reset halt" \
  -c "flash write_image erase /Users/colorcard/ODrive/Firmware/build/ODriveFirmware.elf" \
  -c "reset run" -c exit
```

---

## 5. 配置基线

本台架的日常默认配置见 **§9.2**。以下是更换硬件后的首次配置与校准流程，以 `axis0` 为例。

### 5.1 启动 `odrivetool`

```bash
source ~/.venvs/odrive/bin/activate
odrivetool
```

连接后先确认：

```python
odrv0.vbus_voltage
odrv0.hw_version_major, odrv0.hw_version_minor, odrv0.hw_version_variant
odrv0.fw_version_major, odrv0.fw_version_minor, odrv0.fw_version_revision
```

期望：`vbus_voltage` 约 12 V；`hw_version` 为 3.6、variant 为 56。

### 5.2 首测配置

```python
# ---- 电源/保护 ----
# 12V 电源：15.0；4S LiPo 满电 16.8V：18.0；按实际电源修改
odrv0.config.dc_bus_overvoltage_trip_level = 15.0
# 12V/3S：9.0；4S：12.0
odrv0.config.dc_bus_undervoltage_trip_level = 9.0

# 未接制动电阻时：
odrv0.config.enable_brake_resistor = False
odrv0.config.enable_dc_bus_overvoltage_ramp = False
odrv0.config.dc_max_negative_current = -0.5

# 若已确认 2Ω/50W 制动电阻接在 AUX，按本台架默认设置：
# odrv0.config.brake_resistance = 2.0
# odrv0.config.max_regen_current = 0.0
# odrv0.config.enable_brake_resistor = True
# 过压斜坡仍关闭，dc_max_negative_current 保持 -0.5 A；保存重启后读回制动状态。

# ---- 电机 ----
odrv0.axis0.motor.config.motor_type = MOTOR_TYPE_HIGH_CURRENT
odrv0.axis0.motor.config.pole_pairs = 7
odrv0.axis0.motor.config.torque_constant = 8.27 / 980
# 0.8A 电源首测值；电源升到 3–5A 后再逐步提高到 10A / 5A
odrv0.axis0.motor.config.current_lim = 5.0
odrv0.axis0.motor.config.calibration_current = 2.0
odrv0.axis0.motor.config.resistance_calib_max_voltage = 2.0

# ---- 编码器：ABZ 增量 ----
odrv0.axis0.encoder.config.mode = ENCODER_MODE_INCREMENTAL
odrv0.axis0.encoder.config.cpr = 16384
odrv0.axis0.encoder.config.use_index = False

# ---- 控制器：0.8A 电源首测低速 ----
odrv0.axis0.controller.config.vel_limit = 1.0

# ---- 校准转动电流，和 calibration_current 保持一致 ----
odrv0.axis0.config.calibration_lockin.current = 2.0

# ---- 保存（会重启）----
odrv0.save_configuration()
```

保存后设备会断开，重新运行 `odrivetool` 连接。

### 5.3 必做：用 `shadow_count` 验证 CPR

在电机未上使能、但 ODrive 已上电的情况下，用手把电机转子**缓慢转一整圈**：

```python
before = odrv0.axis0.encoder.shadow_count
# 手动转一圈
after = odrv0.axis0.encoder.shadow_count
after - before
```

判据：

- 约 **+16384 或 -16384**：`cpr = 16384` 正确。
- 约 **+4096 或 -4096**：说明该编码器实际是 4096 counts/rev，把 `cpr` 改成 `4096` 并重新校准。
- 几乎不变或跳变杂乱：检查 5V/A/B/GND、磁铁是否偏心/松动、线序和干扰。

> MKS 标称“4096 steps per full rotation”；TLE5012B-E1000 的 IIF 在 ODrive 4 倍频解码后通常表现为 16384 counts/rev。两者不矛盾，但必须以 `shadow_count` 实测为准。

### 5.4 校准

确保电机可以自由转动、没有重力/弹簧负载：

```python
odrv0.axis0.requested_state = AXIS_STATE_FULL_CALIBRATION_SEQUENCE
```

正常现象：短促“滴”声，电机向一个方向慢转，再反方向转，然后停止。

检查：

```python
dump_errors(odrv0)
odrv0.axis0.motor.config.phase_resistance
odrv0.axis0.motor.config.phase_inductance
odrv0.axis0.encoder.config.offset
odrv0.axis0.encoder.config.direction
```

期望：无错误；`phase_resistance` 在 0.1 Ω 量级（X2212 约 0.133 Ω，含线阻会略高）；`direction` 为 1 或 -1。

### 5.5 闭环与位置测试

```python
odrv0.axis0.requested_state = AXIS_STATE_CLOSED_LOOP_CONTROL
odrv0.axis0.controller.input_pos = 0.25
```

先小幅度移动 0.25 圈。正常后可以逐步增大 `vel_limit`，但不要直接给满速。

退出：

```python
odrv0.axis0.requested_state = AXIS_STATE_IDLE
```

### 5.6 可选：启用 Z/index

确认 Z 线已接且 `shadow_count` 正常后：

```python
odrv0.axis0.encoder.config.use_index = True
odrv0.save_configuration()
# 重启后：
odrv0.axis0.requested_state = AXIS_STATE_ENCODER_INDEX_SEARCH
odrv0.axis0.requested_state = AXIS_STATE_ENCODER_OFFSET_CALIBRATION
odrv0.save_configuration()
```

若没有接 Z，保持 `use_index = False`，每次上电后需要重新做编码器偏置校准。

---

## 6. 机械安装：MKS FocEncoder + X2212

这是本项目最容易出问题的地方。

已知尺寸：

- MKS FocEncoder：四孔中心距 **24.042 mm**，孔径 3.5 mm，外形约 31.05 mm；附带 4 个 ABS 垫块。
- SUNNYSKY X2212：定子底座安装孔 **16 × 19 mm**，4 × M3，螺纹深度约 2.8 mm；标准版后端通常没有编码器安装孔或后伸轴。
- 编码器磁铁：**6 × 2.5 mm 径向充磁**（ diametrically magnetized），不是轴向充磁。
- 推荐磁铁与芯片间距：约 **1 mm**（可用 0.5–2 mm，但必须实测稳定）。

因此需要：

1. 一套支架/转接板：可利用定子底座的 16 × 19 mm 孔固定支架，再把编码器 PCB 固定到转子后方；编码器侧孔距为 24.042 × 24.042 mm。
2. 磁铁固定在**转子**上，随电机轴/转子壳一起转；编码器 PCB 固定在**定子/电机座**上，不能跟着转子转。
3. 磁铁中心与芯片感应中心同轴，偏心尽量 < 0.3 mm。
4. 磁铁用胶固定，防止校准后滑动；滑动是“校准成功但运行异常”的常见原因。
5. 磁铁附近避免铁磁螺丝/垫块，优先用黄铜、铝或塑料；ABS 垫块可用。
6. X2212 是外转子电机，标准版后端不一定有伸出轴。若没有，需要 3D 打印磁铁座，把磁铁粘在转子中心；不要试图把磁铁粘在静止的定子侧。

**在机械安装未确认前，不要上电做闭环。** 磁铁擦碰芯片可能损坏编码器或主板。

---

## 7. 故障排查

| 现象 | 优先检查 |
|---|---|
| 烧完不启动、USB 连不上 | 板型/OTP 是否匹配 `v3.6-56V`；DFU 拨码是否回到 RUN；重新上电 |
| `shadow_count` 不变 | 编码器 5V/A/B/GND；磁铁是否安装/偏心；线序；是否插错 J4 |
| `ERROR_CPR_POLEPAIRS_MISMATCH` | `cpr` 与 `pole_pairs`；编码器是否打滑；磁铁是否松动 |
| `ERROR_PHASE_RESISTANCE_OUT_OF_RANGE` | 相线连接；`calibration_current` / `resistance_calib_max_voltage`；电机是否卡住 |
| 校准后电机剧烈抖动 | 先降 `pos_gain` / `vel_gain`；检查 CPR、编码器方向、磁铁同轴度 |
| 一上电就过压 | `dc_bus_overvoltage_trip_level` 是否仍为 56 V 板默认的 59.9 V；电源电压是否过高 |
| 电机发热/电流上不去 | `current_lim` 是否过低；电源限流；X2212 连续电流不要长期超过 15 A |
| `odrivetool` 找不到设备 | DC 12 V 是否接；USB 是否为数据线；DFU 拨码；macOS USB 权限 |

调试时优先执行：

```python
dump_errors(odrv0)
odrv0.clear_errors()
```

不要在未理解错误原因时反复提高电流或反复校准。

---

## 8. Agent 操作规则

在本仓库工作时，遵循以下规则：

1. **不要擅自烧录、擦除配置或执行电机校准。** 这些操作需要用户明确确认，并确认电机已固定、轴可自由转动、电源限流。
2. **不要猜测板型。** 修改 `CONFIG_BOARD_VERSION` 前必须确认板上标签/OTP/`hw_version_*`；错误板型会导致固件启动即停。
3. **v3.x 烧录只用 `odrivetool legacy-dfu`**，不要用 `dfu`/`new-dfu`。
4. **不要使用仓库里的 `tools/odrivetool` 直接连接设备**：当前 checkout 的 macOS 库是 Git LFS 指针。使用 `~/.venvs/odrive` 中 pip 安装的 0.6.11。
5. **本地固件构建按 §4.2 使用 CMake 和 ARM GNU Toolchain 13.3.rel1。** 若必须用 15.x，先解决 `fibre-cpp/legacy_protocol.cpp:499` 的编译错误，并记录补丁。
6. **不要修改 `report/*.tex`、`analysis/`、`output/`**，除非用户明确要求；这些是本地资料/用户工作。
7. **用户授权将本台架实测改善、且常用模式回归通过的参数保存到 Flash。** 临时试验参数先在 RAM 验证。保存时用 `save_configuration()`，重启后核对参数、两轴空闲及错误位。涉及电流、电压或制动电阻的改动，先在低能量条件下测试。依赖编码器角度的补偿需要确认重启后相位可复现，再启用持久化。
8. **报告时给出完整命令、实际读数和错误码**，不要只说“应该可以”。
9. **进入闭环或切换控制模式前，先把 `input_pos` 同步到 `encoder.pos_estimate`，并清零 `input_vel`/`input_torque`。** 禁止用上一次测试的残留目标直接使能；速度模式未整定时不要用来验证 2 turn/s，见 §9.3。

---

## 9. 验证清单

首次通电按顺序打勾：

- [ ] 不接电机，12 V 上电，USB 连接正常
- [ ] `vbus_voltage` 约 12 V
- [ ] `hw_version` = 3.6 / 56
- [ ] 编码器 5V/A/B/Z/GND 接线正确，未带电插拔
- [ ] `shadow_count` 手转一圈约 ±16384（或按实测改为 ±4096）
- [ ] `pole_pairs = 7`
- [ ] `current_lim = 5 A`，`vel_limit = 1 turn/s`（0.8A 电源首测；电源升级后再提高）
- [ ] `dc_bus_overvoltage_trip_level` 已按电源改为 15–18 V，不是 59.9 V
- [ ] 电机空载、轴可自由转动
- [ ] `AXIS_STATE_FULL_CALIBRATION_SEQUENCE` 无错误
- [ ] `dump_errors(odrv0)` 全部为 0
- [ ] 闭环 0.25 圈位置移动正常，无剧烈抖动
- [ ] 运行 1–2 分钟后电机/驱动温度正常
- [ ] 保存配置并备份 JSON

---

## 9.1 实机验证记录（2026-12-07）

目标板：MKS ODrive V3.6-56V，**2026-12-07 已从厂商 0.5.1 升级到官方 v0.5.6**，电源 12V / 1.8A，电机 SUNNYSKY X2212 KV980 II，编码器 MKS FocEncoder。

升级记录：

- `odrivetool legacy-dfu` 因读不到 MKS 克隆板 OTP 板型而拒绝烧录。
- 改为官方 `ODriveFirmware_v3.6-56V.elf` → `objcopy -O binary` → `dfu-util -a 0 -s 0x08000000:leave -D ODriveFirmware_v3.6-56V.bin`，烧录成功。
- 升级后确认 `fw=0.5.6`、`hw=3.6/56`、`vbus≈12V`。
- 0.5.6 上重新校准：`phase_resistance≈0.115Ω`、`phase_inductance≈1.55e-5 H`、`encoder.phase_offset≈-9318`、`direction=-1`。
- 0.5.6 下 0.1 圈梯形轨迹移动成功，无 `OVERSPEED` / `CONTROL_DEADLINE_MISSED`。
- 机械共振确认：低速闭环时出现约 29–33Hz 颤动，电机带着支架跳动；用手压住电机底座/支架后颤动明显减弱。根因是支架刚性不足/悬臂共振，不是编码器或电机故障。修复优先级：刚性金属底板、缩短悬臂、增加三角筋、避免薄壁 3D 打印件；机械刚性修复后再重新调增益。
- 6.3 分钟低速空载往返测试（0.1 圈/2.5s，`current_lim=2A`）：母线 11.83–12.02V，FET 最高 31.3°C，`Iq` 最大 1.48A，无任何错误；但转子仍有左右扭转颤动，说明不是热/电气故障，需继续处理机械耦合或降低增益。
- 正常速度测试（1 圈往返、约 1 turn/s、`current_lim=2.5A`、`pos_gain=8`、`vel_gain=0.015`）：`Iq` 最大 1.96A，母线 11.83–12.02V，位置误差峰峰值约 0.076 turn，全程无 axis/motor/encoder/controller 错误。说明中速运行正常，低速颤动主要是低速/保持位置时的机械与控制耦合问题。

已验证：

- 编码器手转 10 圈平均值约 **-16371.8 counts/rev**，`cpr = 16384` 正确。
- 1A 低电流电机校准成功：`phase_resistance ≈ 0.114 Ω`，`phase_inductance ≈ 1.4e-5 H`。
- 编码器偏置校准成功：`encoder.config.offset = -9300`，`motor.config.direction = -1`，`encoder.is_ready = True`。
- 直接给 `input_pos` 一个 0.25 圈阶跃（`vel_limit = 1.0`）会触发：
  - `ControllerError.OVERSPEED`
  - `MotorError.CONTROL_DEADLINE_MISSED`
  - `AxisError.CONTROLLER_FAILED`
  
  这是 0.5.1 的已知问题，不是接线或编码器故障。改用梯形轨迹后正常：
  - `controller.config.control_mode = 3`（POSITION_CONTROL）
  - `controller.config.input_mode = 5`（TRAP_TRAJ）
  - `trap_traj.config.vel_limit = 0.5`
  - `trap_traj.config.accel_limit = 0.5`
  - `trap_traj.config.decel_limit = 0.5`
  - 0.1 圈移动成功，无错误。
- 已保存的安全配置：
  - `startup_closed_loop_control = False`
  - `startup_motor_calibration = False`
  - `startup_encoder_offset_calibration = False`
  - `motor.config.pre_calibrated = True`
  - `encoder.config.pre_calibrated = False`（无 index，每次上电需手动做编码器偏置校准）
  - `current_lim = 3.0 A`
  - `calibration_current = 1.5 A`
  - `dc_bus_overvoltage_trip_level = 15.0 V`
  - `dc_max_negative_current = -0.5 A`

注意：不同版本的 `clear_errors` 位置不同：

- 0.5.1：轴级 `odrv0.axis0.clear_errors()`
- 0.5.6：顶层 `odrv0.clear_errors()`

新版 `odrivetool`（0.6.11）的 legacy 接口对旧固件的函数暴露不完全一致，若报 `AttributeError`，无错误时可跳过；需要清错误时直接重启 ODrive。

`axis1` 未接电机/编码器时会出现 `CURRENT_MEASUREMENT_TIMEOUT`、`ENCODER_FAILED`，不影响 `axis0`。

---

## 9.2 当前默认配置与历史调参记录

### 默认配置（2026-12-09 更新 Flash 并重启验证）

适用硬件为 MKS ODrive V3.6-56V、固件 0.5.6、轴 0 的 SUNNYSKY X2212 KV980 II 与 MKS FocEncoder、12 V 限流电源，以及接在 AUX 的 2 Ω / 50 W 制动电阻。GUI 的“恢复确认基线”使用这套配置。

| 项目 | 默认值 |
|---|---|
| 电机 | 7 对极；`torque_constant = 8.27 / 980`；相电阻 0.11495 Ω；相电感 15.49 µH |
| 电流 | `current_lim = 1.0 A`（空载）；`calibration_current = 1.5 A`；`requested_current_range = 25 A`；`current_control_bandwidth = 1300` |
| 编码器 | ABZ 增量，16384 CPR；`bandwidth = 1300`；`use_index = False` |
| 控制方式 | `control_mode = 3`（位置）；`input_mode = 5`（梯形轨迹） |
| 增益 | `pos_gain = 280`；`vel_gain = 0.0035`；`vel_integrator_gain = 0.0025` |
| 速度与轨迹 | 控制器上限 2.0 圈/秒、超速倍率 1.2，限速和超速保护开启；轨迹限速 0.1 圈/秒，加速和减速各 0.1 圈/秒² |
| 母线 | 欠压 9 V，过压 15 V；`dc_max_negative_current = -0.5 A` |
| 制动 | `enable_brake_resistor = True`，`brake_resistance = 2.0 Ω`，`max_regen_current = 0.0 A`；`enable_dc_bus_overvoltage_ramp = False` |
| 启动 | 电机 `pre_calibrated = True`，编码器 `pre_calibrated = False`；轴 0 上电自动电机校准、编码器偏置校准、归零和闭环均关闭 |

2026-12-09 仅将速度积分增益由 0.001 调至 0.0025，位置往返回归和 ±1 圈/秒速度对照见 §9.4。下表为 2026-12-08 的历史结果，当时积分增益为 0.001。实机先进行编码器偏置校准，得到 `phase_offset = -9864`、`direction = -1`。两轮各移动 0.1 圈，保持 2 秒，返回后再保持 2 秒。

| 往返方向 | 目标端 / 起点端 Iq 峰峰值 | 位置误差峰峰值 | 实际采样率 |
|---|---|---|---|
| 正向 0.1 圈后返回 | 0.376 / 0.175 A | 0.00724 圈 | 249.9 Hz |
| 反向 0.1 圈后返回 | 0.483 / 0.144 A | 0.00777 圈 | 249.6 Hz |

- 母线 11.82–12.03 V，两轮结束均确认轴 0 空闲、断使能。板卡、轴、电机、编码器和控制器错误位均为 `0x0`。
- 早期把控制器上限临时设为 0.5 圈/秒时触发 `OVERSPEED`，轴错误 `0x240`、控制器错误 `0x1`。复测沿用原来的 2.0 圈/秒控制器上限，通过轨迹限速约束测试速度。
- 制动通道保存重启后读回 `brake_resistor_armed = True`。空载往返时固件估算制动电流峰值约 0.5 mA，较大回馈工况待验证。
- 执行 `save_configuration()` 后板卡自动重启，已核对两轴 `current_state = 1`、电机均断使能及上述配置。无 Z 相时，重启后 `encoder.is_ready = False`，进入闭环前需做编码器偏置校准。

### 2026-12-07 历史配置与测试结果

以下保留此前的参数和验证数据，供对照。

```text
requested_current_range = 25 A
current_lim = 1.0 A
current_control_bandwidth = 1300
encoder.bandwidth = 1300
pos_gain = 280
vel_gain = 0.005
vel_integrator_gain = 0.001
control_mode = 3 (POSITION_CONTROL)
input_mode = 5 (TRAP_TRAJ)
vel_limit = 2.0
trap_traj.vel_limit = 0.2（低速测试）/ 1.0（1 turn/s 测试）
trap_traj.accel_limit = 0.1（低速）/ 0.5（1 turn/s）
trap_traj.decel_limit = 0.1（低速）/ 0.5（1 turn/s）
```

关键点：

- 必须使用 **25A 电流采样范围**（`requested_current_range=25`），门驱会重新初始化；
- `current_lim=1.0A` 是空载/轻载值，不要直接用于带载运行；
- `encoder.config.pre_calibrated` 仍为 `False`，每次上电后要手动做编码器偏置校准；
- 2026-12-07 验证时编码器 `phase_offset≈-8690`、`direction=-1`。

当时的验证结果如下。

| 测试 | 结果 |
|---|---|
| 0.1 圈保持 2s | `Iq` 峰峰值 **0.147A**，位置误差 0 |
| 0.1 圈、0.2 turn/s | `Iq` 最大 **0.851A**，位置误差峰峰值 **0.0072 turn** |
| 1 turn/s、1 圈往返 | `Iq` 最大 **0.831A**，位置误差峰峰值 **0.0047 turn** |
| 错误 | axis/motor/encoder/controller 全部为 0 |

快速响应补充测试（`current_lim=1.0A`，`trap_traj.vel_limit=2.0`，`accel/decel=2.0`）：

| 测试 | 结果 |
|---|---|
| 0.1 圈快速移动 | 1% 整定时间 **0.43s**，超调 **0.0003 turn**，`Iq` 最大 **0.69A** |
| 0.1 圈快速返回 | 1% 整定时间 **0.42s**，超调 0，`Iq` 最大 **0.65A** |
| 1 圈、2 turn/s 设定 | 1% 整定时间 **1.32s**，实际峰值速度约 **1.74 turn/s**，`Iq` 最大 **0.90A** |
| 错误 | 全部为 0 |

说明：`current_lim=1.0A` 下，1 圈快速移动的实际峰值速度约 1.7 turn/s，未达到设定的 2.0 turn/s；如果要更快的加速/更高速度，需要提高 `current_lim` 并确认电源和散热。

### 历史现象（修复前）

- 0.1 圈低速往返、保持位置、以及 1 turn/s 的 1 圈往返，都能看到/感觉到**转子左右来回颤动**。
- 颤动时电机会带着支架跳动；用手压住电机底座/支架后，**支架跳动明显减弱**，但**转子内部仍有左右摆动**。
- 没有 axis / motor / encoder / controller 错误；母线电压和 FET 温度正常。

### 复现条件

硬件：

- MKS ODrive V3.6-56V（克隆板）
- SUNNYSKY X2212 KV980 II，12N14P，7 对极
- MKS FocEncoder（TLE5012B，ABZ，16384 CPR）
- 12V / 1.8A 可调稳压电源
- 电机空载，编码器磁铁已安装

固件与配置：

- 官方 v0.5.6（2026-12-07 从厂商 0.5.1 升级）
- `startup_closed_loop_control = False`
- `startup_motor_calibration = False`
- `startup_encoder_offset_calibration = False`
- `motor.config.pre_calibrated = True`
- `encoder.config.pre_calibrated = False`（无 index，每次上电手动做 offset calibration）
- 已校准：`phase_resistance≈0.115Ω`，`phase_inductance≈1.55e-5 H`，`encoder.phase_offset≈-9318`，`direction=-1`

`odrivetool 0.6.11` 会把设备命名为 `dev0`，先执行：

```python
odrv0 = dev0
```

若 `encoder.is_ready` 为 `False`，先做：

```python
odrv0.axis0.requested_state = AXIS_STATE_ENCODER_OFFSET_CALIBRATION
```

### 复现测试 A：低速 0.1 圈

```python
odrv0.axis0.controller.config.pos_gain = 8.0
odrv0.axis0.controller.config.vel_gain = 0.015
odrv0.axis0.controller.config.vel_integrator_gain = 0.005
odrv0.axis0.controller.config.control_mode = 3       # POSITION_CONTROL
odrv0.axis0.controller.config.input_mode = 5         # TRAP_TRAJ
odrv0.axis0.controller.config.vel_limit = 5.0
odrv0.axis0.trap_traj.config.vel_limit = 0.2
odrv0.axis0.trap_traj.config.accel_limit = 0.1
odrv0.axis0.trap_traj.config.decel_limit = 0.1
odrv0.axis0.motor.config.current_lim = 2.5

odrv0.axis0.requested_state = AXIS_STATE_CLOSED_LOOP_CONTROL
pos = odrv0.axis0.encoder.pos_estimate
odrv0.axis0.controller.input_pos = pos + 0.1
```

现象：转子可见左右颤动；`Iq` 约 ±1.7A 反复变化，频率约 29–33Hz。

### 复现测试 B：1 turn/s、1 圈往返

```python
odrv0.axis0.trap_traj.config.vel_limit = 1.0
odrv0.axis0.trap_traj.config.accel_limit = 0.5
odrv0.axis0.trap_traj.config.decel_limit = 0.5
odrv0.axis0.motor.config.current_lim = 2.5

odrv0.axis0.requested_state = AXIS_STATE_CLOSED_LOOP_CONTROL
pos = odrv0.axis0.encoder.pos_estimate
odrv0.axis0.controller.input_pos = pos + 1.0
# 3 秒后            = pos
# 再 3 秒后          = pos + 1.0
# 再 3 秒后          = pos
```

现象：没有错误，`Iq` 最大约 1.96A，位置误差峰峰值约 0.076 turn；但主观上仍能感觉到明显来回颤动。

### 已测数据

| 条件 | 结果 |
|---|---|
| 默认增益 `pos=20, vel=0.1667, integ=0.3333`，`current_lim=3A` | `Iq` 峰峰值约 **5.8A**，约 **21Hz**，电流反复打满 3A |
| 软增益 `pos=8, vel=0.015, integ=0.005`，`current_lim=2.5A` | `Iq` 峰峰值约 **3.4–3.6A**，约 **29–33Hz**；保持位置时也振 |
| 更软 `pos=3, vel=0.005, integ=0`，`current_lim=1A` | 保持位置稳定（`Iq` 峰峰值约 0.38A），但 0.05 圈跟踪误差很大（约 0.05 turn） |
| `current_control_bandwidth=500 / encoder.bandwidth=500` | 频率变为约 23Hz，未消除 |
| `current_control_bandwidth=300 / encoder.bandwidth=300` | 频率变为约 33Hz，未消除 |
| 6.3 分钟低速空载往返，`current_lim=2A` | 母线 11.83–12.02V，FET 最高 **31.3°C**，`Iq` 最大 1.48A，无错误；颤动仍在 |
| 1 turn/s、1 圈往返，`current_lim=2.5A` | `Iq` 最大 1.96A，无错误，位置误差峰峰值约 0.076 turn；主观颤动仍明显 |

日志：

```text
~/ODrive/output/firmware/endurance_20261207_195903.csv
~/ODrive/output/firmware/normal_speed_1turn.csv
~/ODrive/output/firmware/tune_*.csv
~/ODrive/output/firmware/endurance_test.py
```

### 已排除或基本排除

- 编码器 CPR：手转 10 圈平均值约 -16371.8，`cpr=16384` 正确。
- 编码器偏置：多次校准成功，`phase_offset≈-9318`，`direction=-1`，无 encoder 错误。
- 电机参数：`R≈0.115Ω`，`L≈1.55e-5 H`，校准成功。
- 0.5.1 固件 bug：已升级到 0.5.6，`OVERSPEED` / `CONTROL_DEADLINE_MISSED` 不再出现。
- 电源/散热：6.3 分钟测试中 FET 仅 31.3°C，母线稳定，无欠压/过压。
- 电流限幅：正常速度下 `Iq` 最大 1.96A，未打满 2.5A，仍有颤动。

### 主要怀疑（按优先级）

1. **转子—磁铁—编码器路径的机械柔性/间隙**
   - 磁铁是否牢固粘在转子上，磁铁座是否有弹性；
   - 编码器 PCB 是否刚性固定，支撑柱是否过长；
   - 转子轴承/外转子壳是否有轴向或径向游隙；
   - 磁铁与芯片间距是否在转动时变化。
2. **电机底座/支架共振**
   - 已确认压住支架会减弱支架跳动，但未根治转子内部摆动；
   - 薄壁 3D 打印件、长悬臂、细支撑柱是高风险结构。
3. **控制环相位滞后/增益**
   - 降低增益能减小振幅，但会牺牲跟踪；
   - 电流环带宽、编码器带宽、位置/速度/积分增益都可能参与。
4. **X2212 齿槽转矩 + 低转子惯量**
   - 12N14P 外转子在极低速下齿槽明显；
   - 位置环为克服齿槽反复加/减电流，可能形成极限环。
5. **克隆板电流采样噪声/偏置**
   - 可能性较低，但建议检查静止时 `Iq` 偏置、三相电流平衡和 `current_meas_phB/phC`。

### 建议其他 AI 的排查顺序

1. **机械隔离测试**
   - 用 C 型夹/木工夹夹住电机底座，确认支架跳动变化；
   - 把电机从支架拆下，用手牢牢握住定子，再做 0.1 圈测试；
   - 分别压住编码器 PCB、磁铁座，观察振动是否变化；
   - 检查磁铁是否打滑：做记号，移动后确认相对转子没有位移。
2. **编码器/电流检查**
   - 手转 10 圈复核 `shadow_count`；
   - 匀速低速转动，记录 `pos_estimate` 的周期性波动，判断磁铁偏心；
   - 静止时读取 `current_meas_phB/phC` 和 `Iq_measured`，检查偏置/噪声；
   - 检查 `phase_offset_float` 是否稳定。
3. **控制实验**
   - 在 `pos=3–8`、`vel=0.005–0.015`、`integ=0–0.005` 之间做稳定边界扫描；
   - 用 **速度模式**（`control_mode=2`，`input_mode=1`）在 0.05–0.2 turn/s 下测试，分离位置环影响；
   - 试 `current_control_bandwidth=200–500`、`encoder.bandwidth=200–500`；
   - 机械检查后再考虑 anticogging 校准，不要用它掩盖结构问题。
4. **对照实验**
   - 换一个编码器或电机（如云台电机）对比；
   - 用刚性金属板替换 3D 打印支架；
   - 增加转子惯量/联轴器，观察频率是否下降。

### 验收标准

修复后至少满足：

- 0.1 圈、0.2 turn/s 往返时，转子无明显可见左右颤动；
- 保持位置 2 秒，`Iq` 峰峰值 < 0.5A；
- 位置误差峰峰值 < 0.01 turn；
- 1 turn/s、1 圈往返仍无错误，`Iq` 不超过 2.5A；
- 连续 5 分钟空载运行，FET 温度 < 50°C，无任何错误。

### 不要做

- 不要为了压住振动把 `current_lim` 直接加到 5A 以上；先确认机械和散热。
- 不要关闭 overspeed / error 检查来掩盖问题。
- 不要把 `encoder.config.pre_calibrated` 设为 True（没有 index，重启后位置未知）。
- 不要在未确认机械刚性前长时间连续运行。
- 不要假设当前 RAM 里的增益已经保存；重启后可能恢复 Flash 中的配置，先读取 `pos_gain` / `vel_gain` / `current_lim`。

---

## 9.3 实机事件：速度模式 2 turn/s 触发 OVERSPEED（2026-12-08）

> **状态：已恢复。** 根因是速度模式沿用位置模式的增益，并且目标速度贴着 `vel_limit` 运行；不是编码器、电源或硬件故障。

### 现象

在新 GUI 的“速度控制”页把目标设为 **2 turn/s** 后，电机断使能，界面报错。抓到的锁存值：

| 字段 | 原始值 | 解码 |
|---|---|---|
| `axis0.error` | `576`（`0x240`） | `MOTOR_FAILED` + `CONTROLLER_FAILED`（汇总位） |
| `axis0.controller.error` | `1` | **`OVERSPEED`（根因）** |
| `axis0.motor.error` | `4563402752`（`0x110000000`） | bit 28 `UNKNOWN_TORQUE` + bit 32 `UNKNOWN_VOLTAGE_COMMAND`（断使能后的级联位） |
| `vbus_voltage` | `11.94 V` | 正常，无欠压 |
| `FET 温度` | `29.9 °C` | 正常，无过温 |
| `Iq_setpoint` | `-1.0 A` | 电流限制已打满 |

### 当时的配置

```text
control_mode        = 2（VELOCITY_CONTROL）
input_mode          = 1（PASSTHROUGH）
input_vel           = 2.0 turn/s
vel_limit           = 2.0 turn/s
vel_limit_tolerance = 1.2
current_lim         = 1.0 A
pos_gain            = 280
vel_gain            = 0.005
vel_integrator_gain = 0.001
```

### 根因

- 固件的超速判据是**实际速度**：
  ```text
  |vel_estimate| > vel_limit × vel_limit_tolerance
  = 2.0 × 1.2 = 2.4 turn/s
  ```
- 速度模式直接使用 `vel_gain` / `vel_integrator_gain`。这两个值是按位置模式整定的，`vel_gain=0.005` 对纯速度环偏软，更容易出现积分饱和；`Iq_setpoint` 已经打到 `-1.0 A`，说明速度环在持续加电流。实际转速一旦冲过 2.4 turn/s 就触发 `OVERSPEED`。
- 目标速度正好等于 `vel_limit`，只留下 20% 的超调余量。速度模式直通输入没有梯形轨迹限制，任何超调都会直接撞上保护阈值。
- 之前 §9.2 的“2 turn/s、1 圈”成功记录用的是**位置模式 + 梯形轨迹**：轨迹发生器把速度限制在 2.0 turn/s，实际峰值约 1.74 turn/s，所以不会触发。两者不是同一种控制路径。

### 已执行的恢复

轴已恢复为空闲的位置模式，**没有再次让电机运动**：

```python
odrv0.clear_errors()
odrv0.axis0.controller.input_pos = odrv0.axis0.encoder.pos_estimate  # 22.78565979
odrv0.axis0.controller.input_vel = 0
odrv0.axis0.controller.input_torque = 0
odrv0.axis0.controller.config.control_mode = 3   # POSITION_CONTROL
odrv0.axis0.controller.config.input_mode = 5     # TRAP_TRAJ
```

恢复后读数：

```text
axis0.error          0
motor/encoder/controller error 0
current_state        1（空闲）
encoder.is_ready     True
input_pos            22.78565979 turn（与 pos_estimate 一致）
current_lim          1.0 A
trap_traj.vel_limit  0.2
```

这次历史恢复只改了 RAM，Flash 当时仍为 2026-12-07 的历史配置。后续写入的默认配置见 §9.2。

### GUI 已加入的保护

- 总览页“进入闭环”现在会先把 `input_pos` 同步到当前位置，并把 `input_vel`、`input_torque` 清零，再写 `requested_state=8`。避免上一次测试的残留目标在使能瞬间造成跳变或高速自转。
- 错误面板增加“清除错误”，调用 0.5.6 的顶层 `clear_errors()`；`OVERSPEED` 是锁存错误，不清除无法再次使能。
- 速度模式拒绝大于 `vel_limit × 0.8` 的目标，并提示速度增益是按位置模式整定的。要跑 2 turn/s 时，应改用位置模式 + 梯形轨迹。
- 错误解码把 `MOTOR_FAILED` / `CONTROLLER_FAILED` 标为汇总位，把 `UNKNOWN_TORQUE` / `UNKNOWN_VOLTAGE_COMMAND` 标为断使能后的常见级联位，避免把伴随位误判成多个硬件故障。

### 正确复现 2 turn/s

使用位置模式和梯形轨迹，先确认轴空闲、编码器就绪：

```python
odrv0.clear_errors()
odrv0.axis0.controller.config.control_mode = 3
odrv0.axis0.controller.config.input_mode = 5
odrv0.axis0.controller.config.vel_limit = 2.0
odrv0.axis0.trap_traj.config.vel_limit = 2.0
odrv0.axis0.trap_traj.config.accel_limit = 2.0
odrv0.axis0.trap_traj.config.decel_limit = 2.0
odrv0.axis0.motor.config.current_lim = 1.0

pos = odrv0.axis0.encoder.pos_estimate
odrv0.axis0.controller.input_pos = pos      # 先锁在当前位置
odrv0.axis0.requested_state = AXIS_STATE_CLOSED_LOOP_CONTROL

# 等待进入闭环后，再发 1 圈往返目标：
odrv0.axis0.controller.input_pos = pos - 1.0
# 等待到位后再：
odrv0.axis0.controller.input_pos = pos
```

按 §9.2 的实测，预期实际峰值约 **1.74 turn/s**、`Iq` 最大约 **0.90 A**、无错误。不要在未同步 `input_pos` 的情况下直接使能，否则电机可能会追赶一个很久以前的目标。

### 不要做

- 不要用速度模式（`control_mode=2`）直接验证 2 turn/s；当前 `vel_gain` / 积分没有为速度环整定。
- 不要把目标速度设成等于或接近 `vel_limit`；至少留 20% 余量，当前 GUI 限制为 80%。
- 不要为了跑高速而提高 `vel_limit`、关闭 `enable_overspeed_error` 或加大 `current_lim` 来掩盖超调。
- 如果要整定速度模式，从 0.05–0.2 turn/s 开始，空载、低电流、每次只改一个增益，并同时观察实际速度和 `Iq`。

---

## 9.4 实机复测：1 圈/秒速度波动与转矩前馈（2026-12-09）

轴 0 空载、相电流限幅 1.0 A、控制器速度上限 2 圈/秒。0.5.6 的原生齿槽标定在第一处非零采样点无法稳定停住。把速度环比例增益直接调高后，0.2 圈/秒仍出现原地摆动。改用正反向连续转动，从 `Iq_setpoint` 提取可重复的 14 阶和 28 阶分量，按编码器角度通过 `input_torque` 施加前馈。对照时编码器带宽为 450 rad/s，`vel_gain = 0.0035`，`vel_integrator_gain = 0.004`。

| 1 圈/秒稳态速度 RMSE | 前馈关闭 | 前馈开启 | 再次关闭 |
|---|---:|---:|---:|
| 正转 | 0.115 | 0.067 | 0.113 |
| 反转 | 0.131 | 0.085 | 0.129 |

速度由原始计数的 50 ms 差分计算，单位为圈/秒。补偿开启时 `Iq` 实测峰值约 0.64 A，未触发保护。该结论限空载 ±1 圈/秒，0.2 圈/秒起转及带载效果仍待验证。

需要复测时，先确认电机已固定、空载且可连续自由转动，关闭 GUI 以释放 USB，并确认编码器偏置已就绪。从仓库根目录运行以下命令。

```bash
~/.venvs/odrive/bin/python -m tools.velocity_cogging_test --serial 3255347A3435
```

命令会在同一次上电内学习相位并运行关闭、开启、再关闭的双向对照，打印临时目录及各轮结果。无 Z 相基准时，每次运行重新学习相位。测试结束后两轴回到空闲、断使能，恢复运行前的控制参数。前馈仅在试验期间生效。

同日进一步比较可长期保存的参数。450 rad/s 带宽和 0.004 积分增益组合使位置往返误差由 0.00779 圈增至 0.01977 圈，放弃作为全局默认值。保留编码器带宽 1300 rad/s，仅把积分增益从 0.001 调至 0.0025，位置往返误差为 0.00765 圈（旧值 0.00769 圈），两端保持电流峰峰值分别为 0.365 A 和 0.362 A。不加前馈时，1 圈/秒速度 RMSE 正转从 0.166 降至 0.102、反转从 0.133 降至 0.089 圈/秒。

通过回归后已调用 `save_configuration()`。设备重启后读回积分增益 0.0025、相电流限幅 1.0 A、编码器带宽 1300 rad/s、两轴空闲断使能及错误码 `0x0`。前馈系数依赖本次上电的编码器相位，由复测脚本重新学习。

---

## 10. 提交规范

- 每完成一段独立工作（注释、构建配置、修复、文档、测试脚本等）就提交一次 commit。
- 提交信息格式：
  ```text
  feat: 中文描述
  fix: 中文描述
  ```
- 一个 commit 只做一个主题；不要把生成物、日志、嵌套仓库或本地资料混进代码提交。
- 提交前至少确认：
  - `git diff --check` 无空白错误；
  - 代码改动已通过 CMake 编译；
  - 纯注释改动已做过去注释后的代码等价检查。

---

## 11. 来源

公开资料（访问日期 2026-12-07）：

- SUNNYSKY 官方 X2212 参数页：<https://en.rcsunnysky.com/x-fixedwingseries/1101.html>
- SUNNYSKY X2212 安装孔/工程尺寸（经销商资料，二手来源）：<https://www.hkcorewing.com/products/FPV-Motor/_SUNNYSKY-X2212-980-2450KV-Brushless-Motor.html>
- Makerbase MKS FocEncoder 产品页：<https://makerbase3d.com/product/makerbase-mks-focencoder-magnetic-encoder-tle5012b/>
- MKS FocEncoder 规格（5 V、14 mA、4096 steps）：<https://www.devicemart.co.kr/goods/view?no=15775542>
- Infineon TLE5012B 数据手册：<https://www.infineon.com/assets/row/public/documents/30/49/infineon-tle5012b-exxxx-datasheet-en.pdf>
- ODrive v0.5.6 文档：<https://docs.odriverobotics.com/v/0.5.6/getting-started.html>
- ODrive v0.5.6 编码器文档：<https://docs.odriverobotics.com/v/0.5.6/encoders.html>
- ODrive v0.5.6 固件发布：<https://github.com/odriverobotics/ODrive/releases/tag/fw-v0.5.6>
- ODrive 社区 TLE5012B/CPR 讨论：<https://discourse.odriverobotics.com/t/magnet-encoders/337>

本地资料：

- `hardware/board/MKS-ODrive-V3.6-56V/schematic_v3.6.pdf`（确认 500 µΩ 采样电阻、板级接口）
- `hardware/vendor-firmware/v3.6-56V/ODriveFirmware_v3.6-56V.elf`（厂商固件）
- `report/odrive_firmware_analysis.tex`（阅读指南、固件架构、启动、保护与构建矩阵）
- `report/odrive_simulation_plan.tex`（后续仿真/台架验证计划）

---

## 12. 待实测确认

以下项目没有在实机上验证，不要当成既定事实：

- [ ] `shadow_count` 一圈到底是 16384 还是 4096（决定最终 `cpr`）
- [ ] MKS FocEncoder 的 Z 相是否已引出/可用的 index 行为
- [ ] X2212 + MKS FocEncoder 的转接板尺寸与磁铁间隙
- [ ] 12 V 电源的实际限流能力，以及较大回馈时制动电阻的耗能表现
- [ ] 10 A / 15 A 连续运行下的电机和驱动温度
- [ ] 最高可用转速（受编码器、机械、母线电压限制）
- [ ] 是否需要把 `encoder.config.bandwidth` 从默认值提高到 2000–3000
- [ ] 速度模式（`control_mode=2`）下 X2212 的低速起转、带载增益和最大安全速度。空载 ±1 圈/秒速度模式对照见 §9.4，2 圈/秒超速事件见 §9.3。

