# ODrive 专用控制台

面向本仓库硬件组合的本地 Web 控制台：

- MKS ODrive V3.6-56V（固件 0.5.6）
- SUNNYSKY X2212 KV980 II（7 对极）
- MKS FocEncoder（TLE5012B，ABZ 增量，16384 CPR）
- 12V 电源，空载确认配置 `current_lim = 1.0 A`

界面为明亮工业风，中文标签，只保留实际调试需要的功能。当前版本只操作
`axis0`，不提供多轴切换。

## 启动与停止

```bash
./GUI/start.sh     # 启动后端并打开 http://127.0.0.1:5001/
./GUI/stop.sh      # 停止后端
```

端口使用 5001，避开 macOS AirPlay 占用的 5000。GUI 退出按钮也会关闭后端；
关闭浏览器标签后，后端会在没有心跳和遥测连接时自动退出。

## 功能

| 页面 | 内容 |
|---|---|
| 总览 | 母线电压、Iq、位置、速度、温度、轴状态、错误位解码、开机自检、快速操作、实时趋势 |
| 运动控制 | 位置 / 速度 / 转矩三种模式；梯形轨迹；增益与限流；相对步进；编码器与电机校准入口 |
| 参数配置 | 电源保护、电机、编码器、控制器四组常用参数；逐项修改与按节应用；确认基线一键恢复；高级属性读写 |
| 实时曲线 | 母线电压、Iq、速度、位置、FET 温度、母线电流；4 Hz 采样；暂停显示；CSV 导出 |
| 命令台 | `odrivetool` 风格读取 / 赋值 / 方法调用；`dump_errors`；操作日志 |

所有设备访问都通过一条 WebSocket 完成：遥测、读取、写入、方法调用共用同一个
连接，避免 USB 句柄竞争。

## 确认基线

“恢复确认基线”写入 `AGENTS.md` §9.2 的空载默认配置。适用于接有 2 Ω / 50 W
AUX 制动电阻的 12 V 台架。

```text
current_lim = 1.0 A          calibration_current = 1.5 A
pos_gain = 280               vel_gain = 0.0035
vel_integrator_gain = 0.001  control_mode = 3 / input_mode = 5
轨迹限速 0.1 圈/秒           加减速各 0.1 圈/秒²
phase_resistance = 0.11495 Ω phase_inductance = 15.49 µH
encoder = ABZ / 16384 CPR    use_index = false
过压 15 V / 欠压 9 V         回馈限流 -0.5 A
制动电阻 2 Ω，启用           过压斜坡关闭
```

恢复基线不会重新跑电机校准。它会把上次失败校准留下的
`phase_inductance = Infinity` 替换回实测值，并设置 `pre_calibrated = True`。

编码器偏置校准仍需每次上电后手动执行；完成后再进入闭环。

## 安全规则

- 不要给 X2212 通 56V；电机额定 2–4S。
- 未接 2Ω 制动电阻时，保持 `enable_brake_resistor = False`。
- 校准会让电机转动，执行前确认电机固定、轴可自由转动、周围无杂物。
- 重新电机校准前先应用“安全校准参数”（3A / 1A / 0.5V），否则 X2212 的
  15 µH 电感容易触发 `CURRENT_LIMIT_VIOLATION`。
- `current_lim = 1.0 A` 仅适用于空载/轻载；带载前先提高电源限流并确认散热。
- 界面里的“保存到 Flash”会让设备重启，USB 连接短暂中断，之后自动重连。

## 架构

- 后端：Flask + flask-sock，`backend/app/app.py`。REST 负责设备扫描和 API
  元数据；`/api/devices/<serial>/telemetry` 同时承载遥测和全部读写请求。
- 前端：React 18 + Vite，无 Chakra UI / Redux / 图表库。样式在
  `frontend/src/styles.css`，趋势图是原生 canvas。
- 前端构建产物在 `frontend/dist/`，由后端在 standalone 模式下直接托管。

```text
GUI/
├── start.sh / stop.sh
├── backend/
│   ├── app/                 Flask API、遥测、设备锁、生命周期
│   └── run_standalone.py
└── frontend/
    ├── src/
    │   ├── api/             设备扫描与 WebSocket 客户端
    │   ├── hooks/           设备状态、遥测历史、连接生命周期
    │   ├── components/      布局、通用控件、趋势图
    │   ├── pages/           总览、运动、配置、曲线、命令台
    │   └── utils/           路径、格式化、错误解码、确认基线
    └── dist/                构建产物（不提交）
```

## 开发

依赖 Python 3.10+ 和 Node.js 18+。

```bash
./GUI/install.sh                 # 首次安装后端 venv 与前端依赖
cd GUI/frontend
npm run dev                      # 同时启动后端 5000 与前端 3000
npm run mock_dev                 # 无硬件，使用 mock 设备
npm run lint
npm run build
```

修改前端源码后必须重新 `npm run build`，`start.sh` 直接托管 `dist/`。

## 上游来源

后端来自 [MoonLighTingPY/odrive3.6_web_gui](https://github.com/MoonLighTingPY/odrive3.6_web_gui)，
前端已整体重写。来源与版本信息见 [UPSTREAM.md](UPSTREAM.md)。
