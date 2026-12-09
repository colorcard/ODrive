# ODrive 专用控制台

面向本仓库硬件组合的本地 Web 控制台：

- MKS ODrive V3.6-56V（固件 0.5.6）
- SUNNYSKY X2212 KV980 II（7 对极）
- MKS FocEncoder（TLE5012B，ABZ 增量，16384 CPR）
- 12V 电源，空载确认配置 `current_lim = 1.0 A`

界面采用黑白工程手稿风格，中文标签。当前版本只操作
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
| 电机工作台 | 实时电机剖面、模式切换、相对步进、绝对位置预览、速度与转矩目标、整定、校准、0.1 圈往返和独立采集 |
| 总览 | 开机自检、轴状态、母线和温度、锁存错误解码与清错前现场 |
| 参数配置 | 电源、电机、编码器和控制器参数，基线恢复，Flash 差异预览和重启后读回校验 |
| 实时曲线 | 约 4 Hz 的母线、电流、速度、位置和温度趋势，支持暂停显示与 CSV 导出 |
| 命令台 | `odrivetool` 风格读取 / 赋值 / 方法调用；`dump_errors`；操作日志 |

遥测、读写和工作台命令共用一条 WebSocket。独立采集由本地后端通过 USB 批量读取，
与低频遥测共用设备锁。顶部始终显示轴状态、使能状态和 USB 软件停止入口。

剖面以编码器实测角度更新外转子，位置闭环时叠加当前轨迹角度。偏置未就绪时，
图中仍可查看基于上电计数零位的相对角度。切换模式时先选目标模式，再应用到设备。

## 0.1 圈往返

1. 在总览确认轴 0 空闲、编码器已就绪、无锁存故障，确认电机固定且空载可自由转动。
2. 在工作台使用位置模式和梯形轨迹。台架要求约 12 V、15 V 过压保护、运行限流
   ≤ 1 A、轨迹速度 ≤ 0.2 圈/秒、加减速 ≤ 0.4 圈/秒²。
3. 预览起点、目标、方向和限制后运行。测试前进 0.1 圈、保持 2 秒、返回、
   再保持 2 秒，然后读回轴空闲和断使能。断开浏览器连接会取消测试，
   测试期间的电机使能由固件看门狗保护。
4. 在同一时间轴对照给定、实测与事件。结果显示两段保持的 Iq 峰峰值、
   往返位置误差、实际采样率和缺口。验收按至少 200 Hz、无超过 25 ms 的采样缺口、
   两段 Iq 峰峰值低于 0.5 A、往返位置误差峰峰值低于 0.01 圈且错误位全零判断。
   下载 ZIP 保存原始 CSV 和包含参数、事件与指标的 JSON 快照。

独立采集可记录 1–305 秒，启动采集不会使能电机。采集使用主机单调时钟给 USB
读数打时间戳，实际采样率受设备和主机负载影响。后端内存保留最近一次采集，
启动下一次采集或退出服务前可导出归档。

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
- “保存到 Flash”先预览本会话改动。保存后设备会重启，界面会按同一序列号重连并读回核对，
  随后提示手动做编码器偏置校准。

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

从仓库根目录运行模拟回归测试。

```bash
(cd GUI/backend && .venv/bin/python -m unittest discover -s tests)
```

## 上游来源

后端来自 [MoonLighTingPY/odrive3.6_web_gui](https://github.com/MoonLighTingPY/odrive3.6_web_gui)，
前端已整体重写。来源与版本信息见 [UPSTREAM.md](UPSTREAM.md)。
