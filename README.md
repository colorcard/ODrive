# ODrive v3.6-56V 自定义 FOC 固件

这是基于 **ODrive v3.x 经典固件** 的个人定制 FOC 驱动项目，目标硬件是 MKS ODrive V3.6-56V 克隆板。

当前固件已从上游 0.5.1 升级到官方 **0.5.6**，构建系统已统一为 **CMake**，不再使用 Tup。

## 当前硬件

| 部件 | 型号 | 关键信息 |
|---|---|---|
| 驱动板 | MKS ODrive V3.6-56V | STM32F405RGT6，双轴，12–56V，500µΩ 采样电阻 |
| 电机 | SUNNYSKY X2212 KV980 II | 12N14P，7 对极，KV 980，2–4S |
| 编码器 | MKS FocEncoder | TLE5012B，ABZ，5V，16384 CPR（ODrive 计数） |
| 电源 | 12V 可调稳压电源 | 当前测试限流 1.8A |

详细参数、接线、校准和实测记录见：

- **[AGENTS.md](AGENTS.md)**：硬件、构建、烧录、配置、故障与实机测试记录
- **[hardware/README.md](hardware/README.md)**：原理图、数据手册、厂商固件索引
- **[report/odrive_beginner_guide.pdf](report/odrive_beginner_guide.pdf)**：新手入门指南（接线、启动、状态机、校准、控制环）
- **[report/README.md](report/README.md)**：中文入门指南、固件分析与仿真验证报告

## 快速入口

| 我想…… | 先看 |
|---|---|
| 第一次接触这个项目 | `report/odrive_beginner_guide.pdf` |
| 了解项目全貌 | 本 README + `AGENTS.md` §1 |
| 构建固件 | 本文“构建”一节 |
| 烧录固件 | 本文“烧录”一节 + `AGENTS.md` §4 |
| 配置电机/编码器 | `AGENTS.md` §5 + 本文“连接与配置” |
| 用 GUI 监控/调参 | 本文“GUI” + `GUI/README.md` |
| 看硬件资料 | `hardware/README.md` |
| 看入门指南/分析报告 | `report/README.md` |
| 读代码 | 本文“代码阅读顺序” |
| 查已知问题 | `AGENTS.md` §7、§9.2 |

## 目录结构

```text
Firmware/       CMake 固件工程（唯一构建入口）
hardware/       板卡原理图、数据手册、厂商固件、教程
report/         中文固件分析与仿真报告（.tex + PDF）
tools/          odrivetool、Python 包、Fibre 接口生成器
docs/           上游 Sphinx 文档（参考用）
analysis/       上游电机/控制分析脚本（参考用）
GUI/            现代 Web GUI（ODrive v0.5.x/0.6.x，React + Flask）
output/         本地测试日志、配置备份、工作文件
AGENTS.md       本项目硬件/配置/测试的长期记录
```

注意：

- `tools/odrive` 和 `tools/fibre-tools` **不要删**，CMake 代码生成和 `odrivetool` 依赖它们。
- `GUI/` 是本地使用的现代 Web GUI，启动方式见下文；`docs/`、`analysis/` 是上游参考内容，不参与固件构建。
- Makerbase 厂商资料已整理到 `hardware/`，不再保留独立的 `ODrive-MKS/` 仓库。

## 构建

### 依赖

- CMake 3.21+
- Ninja
- ARM GNU Toolchain **13.3.rel1**
- Python 3，安装 `PyYAML`、`Jinja2`、`jsonschema`

不再需要 Tup 或 macFUSE。

### 配置与编译

从仓库根目录执行：

```bash
cmake -S Firmware -B Firmware/build -G Ninja \
  -DARM_COMPILER_PATH="$HOME/toolchains/arm-gnu-toolchain-13.3.rel1-darwin-arm64-arm-none-eabi/bin" \
  -DCONFIG_BOARD_VERSION=v3.6-56V \
  -DCMAKE_BUILD_TYPE=Release \
  -DCONFIG_STRICT=ON

cmake --build Firmware/build --parallel 8
```

如果工具链已经在 `PATH` 中，可以省略 `-DARM_COMPILER_PATH`。

产物：

```text
Firmware/build/ODriveFirmware.elf
Firmware/build/ODriveFirmware.hex
Firmware/build/ODriveFirmware.bin
Firmware/build/ODriveFirmware.map
Firmware/build/compile_commands.json
```

`compile_commands.json` 供 VSCode IntelliSense 使用。

### VS Code IntelliSense

`autogen/` 是 CMake 在 `Firmware/build/autogen` 生成的，不需要手动创建。VS Code 配置分两处：

- 根目录 `.vscode/settings.json` 指向 `Firmware/build/compile_commands.json`；
- `Firmware/.vscode/c_cpp_properties.json` 的 `includePath` 包含 `Firmware/build`，而不是
  `Firmware/build/autogen`。

如果仍然提示找不到 `autogen/interfaces.hpp`，先确认
`Firmware/build/compile_commands.json` 存在，然后在 VS Code 执行
“C/C++: Reset IntelliSense Database” 或重新加载窗口。

## 烧录

### DFU

板子进入 DFU 模式后：

```bash
dfu-util -a 0 -s 0x08000000:leave -D Firmware/build/ODriveFirmware.bin
```

### ST-Link

```bash
openocd -f interface/stlink.cfg -f target/stm32f4x.cfg \
  -c init -c "reset halt" \
  -c "flash write_image erase Firmware/build/ODriveFirmware.elf" \
  -c "reset run" -c exit
```

MKS 克隆板可能读不到 OTP，官方 `legacy-dfu` 可能拒绝烧录；此时用 `dfu-util` 或 ST-Link。厂商恢复固件在 `hardware/vendor-firmware/`。

## 连接与配置

```bash
source ~/.venvs/odrive/bin/activate
odrivetool
```

`odrivetool 0.6.11` 可能把设备命名为 `dev0`：

```python
odrv0 = dev0
odrv0.vbus_voltage
odrv0.hw_version_major, odrv0.hw_version_minor, odrv0.hw_version_variant
```

每次上电后需要手动做编码器偏置校准：

```python
odrv0.axis0.requested_state = AXIS_STATE_ENCODER_OFFSET_CALIBRATION
```

校准完成后：

```python
odrv0.axis0.requested_state = AXIS_STATE_CLOSED_LOOP_CONTROL
pos = odrv0.axis0.encoder.pos_estimate
odrv0.axis0.controller.input_pos = pos + 0.1
```

当前安全配置、增益、限流和实测数据见 `AGENTS.md` §5、§9.2。

## GUI

```bash
./GUI/start.sh
```

浏览器会打开 <http://127.0.0.1:5001/>。停止：

```bash
./GUI/stop.sh
```

GUI 支持 v0.5.x/0.6.x，包含 Dashboard、配置向导、实时曲线、Inspector 和命令控制台。
端口使用 5001，避免与 macOS AirPlay 的 5000 冲突。完整说明见 `GUI/README.md`。

## 代码阅读顺序

```text
Firmware/MotorControl/main.cpp      启动、FreeRTOS、control_loop_cb
→ Firmware/Board/v3/board.cpp       TIM/ADC/PWM/中断时序
→ Firmware/MotorControl/axis.cpp    轴状态机与校准
→ Firmware/MotorControl/controller.cpp  位置/速度环、轨迹
→ Firmware/MotorControl/motor.cpp  转矩/电流环、保护
→ Firmware/MotorControl/foc.cpp    Clarke/Park、SVM
→ Firmware/MotorControl/encoder.cpp 编码器、PLL
→ Firmware/odrive-interface.yaml    设备对象模型
```

更完整的代码导航见 `AGENTS.md` 和 `report/` 里的中文分析。

## 已移除的上游内容

为了保持项目聚焦于自定义 FOC 固件，以下内容已移除：

- Tup 构建体系
- Dockerfile / dockerbuild.sh
- Arduino 库
- GitHub Actions 与 release action

当前构建只走 CMake；本地测试日志和备份保留在 `output/`，未纳入版本管理。

## 上游资料

- 上游仓库：<https://github.com/odriverobotics/ODrive>
- 官方文档：<https://docs.odriverobotics.com/>
- ODrive 论坛：<https://discourse.odriverobotics.com/>

## License

上游代码保留 MIT License，见 `LICENSE.md`。`hardware/` 中的厂商资料遵循其各自来源的许可。
