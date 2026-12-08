// Curated presentation schema for the configuration wizard.
//
// This is the *presentation* layer that gives the data-driven registry friendly
// labels, units, tooltips, and an essential/advanced split — without
// reintroducing hardcoded command generation or fabricated defaults. Each field
// references a REAL property path (template form, `axis{n}...`); the value type
// and enum options come from the data-driven registry at runtime, and reads /
// writes / change-detection go through the thin backend + configDiff.
//
// Paths here are for the 0.5.x line (the fully-curated firmware). 0.6.x nests
// motor config differently; `resolvePath` maps the few that moved.

export const STEPS = [
  { id: 'power', label: '电源', description: '母线保护与电流限制' },
  { id: 'motor', label: '电机', description: '电机类型与电气参数' },
  { id: 'encoder', label: '编码器', description: '编码器类型与校准' },
  { id: 'control', label: '控制', description: '控制模式、增益与限幅' },
  { id: 'interface', label: '接口', description: 'CAN、UART、Step/Dir 与安全' },
  { id: 'apply', label: '应用', description: '检查并写入配置' },
]

// f = field helper. importance defaults to 'essential'.
const f = (path, label, opts = {}) => ({
  path,
  label,
  importance: 'essential',
  decimals: 2,
  step: 0.1,
  ...opts,
})

/**
 * Per-step field definitions. `axisScoped` marks steps whose paths use `axis{n}`
 * (expanded to the selected axis); others are global device config.
 */
export const SCHEMA = {
  power: {
    axisScoped: false,
    groups: [
      {
        title: '直流母线电压保护',
        fields: [
          f('config.dc_bus_overvoltage_trip_level', '过压保护阈值', { unit: 'V', decimals: 1, step: 0.5, tooltip: 'Bus voltage above which the ODrive disconnects to protect itself.' }),
          f('config.dc_bus_undervoltage_trip_level', '欠压保护阈值', { unit: 'V', decimals: 1, step: 0.5, tooltip: 'Bus voltage below which the ODrive disconnects (e.g. battery protection).' }),
        ],
      },
      {
        title: '电流限制与制动',
        fields: [
          f('config.dc_max_positive_current', '最大正向母线电流', { unit: 'A', decimals: 1, step: 1, tooltip: 'Maximum current drawn from the power supply. Typically your PSU/battery rating (e.g. 10–40 A).' }),
          f('config.dc_max_negative_current', '最大反向母线电流', { unit: 'A', decimals: 1, step: 0.1, tooltip: 'Maximum regenerative current returned to the supply. Must be negative (e.g. -1). With a brake resistor this can be small.' }),
          f('config.max_regen_current', '最大回馈电流', { unit: 'A', decimals: 1, step: 0.5, tooltip: 'Limit on regenerative braking current. Start at 0 if unsure.' }),
          f('config.brake_resistance', '制动电阻', { unit: 'Ω', decimals: 2, step: 0.1, tooltip: 'Resistance of the connected brake resistor (ODrive ships with 2Ω). Set 0 to disable.' }),
        ],
      },
    ],
    advanced: [
      {
        group: 'Overvoltage Ramp',
        fields: [
          f('config.dc_bus_overvoltage_ramp_start', 'OV Ramp Start', { unit: 'V', decimals: 1, importance: 'advanced', tooltip: 'Voltage at which current ramp-down begins.' }),
          f('config.dc_bus_overvoltage_ramp_end', 'OV Ramp End', { unit: 'V', decimals: 1, importance: 'advanced', tooltip: 'Voltage at which the motor is fully disabled.' }),
        ],
      },
    ],
  },

  motor: {
    axisScoped: true,
    groups: [
      {
        title: '电机',
        fields: [
          f('axis{n}.motor.config.motor_type', '电机类型', { kind: 'enum', enumName: 'ODrive.Motor.MotorType', tooltip: 'High Current for most BLDC/PMSM motors, Gimbal for high-resistance gimbal motors.' }),
          f('axis{n}.motor.config.pole_pairs', '极对数', { unit: 'pairs', decimals: 0, step: 1, tooltip: 'Number of magnet pole pairs (magnets ÷ 2).' }),
          f('axis{n}.motor.config.torque_constant', '转矩常数（Kt）', { unit: 'Nm/A', decimals: 4, step: 0.001, derivedFromKv: true, tooltip: 'Nm per amp. Computed from motor Kv: Kt = 8.27 / Kv.' }),
          f('axis{n}.motor.config.current_lim', '电流限制', { unit: 'A', decimals: 1, step: 1, tooltip: 'Maximum phase current. Gimbal motors ~10 A; hobby/high-current motors 20–100 A. Keep below your PSU and motor rating.' }),
        ],
      },
      {
        title: '校准',
        fields: [
          f('axis{n}.motor.config.calibration_current', '校准电流', { unit: 'A', decimals: 2, step: 0.1, tooltip: 'Current applied while measuring motor resistance/inductance.' }),
          f('axis{n}.motor.config.phase_resistance', '相电阻', { unit: 'Ω', decimals: 4, step: 0.001, tooltip: 'Motor winding resistance (measured by calibration).' }),
          f('axis{n}.motor.config.phase_inductance', '相电感', { unit: 'H', decimals: 6, step: 0.00001, tooltip: 'Motor winding inductance (measured by calibration).' }),
          f('axis{n}.motor.config.torque_lim', '转矩限制', { unit: 'Nm', decimals: 2, step: 0.1, tooltip: 'Maximum commanded torque. Leave at Inf to be bounded only by the current limit; set ~2–5× your load torque to cap it.' }),
          f('axis{n}.motor.config.pre_calibrated', '已完成预校准', { kind: 'boolean', tooltip: 'Skip motor calibration on startup using stored resistance/inductance. Set after a successful calibration.' }),
        ],
      },
    ],
    advanced: [
      {
        group: 'Current Control',
        fields: [
          f('axis{n}.motor.config.current_control_bandwidth', '电流环带宽', { unit: 'rad/s', decimals: 0, step: 10, importance: 'advanced', tooltip: 'Speed of the current control loop. Higher tracks faster but is noisier; 1000 rad/s is a safe default.' }),
          f('axis{n}.motor.config.requested_current_range', '请求电流量程', { unit: 'A', decimals: 1, importance: 'advanced', tooltip: 'Full-scale current the sensors are configured for. Set somewhat above your current limit; lower ranges give finer resolution.' }),
          f('axis{n}.motor.config.current_lim_margin', '电流限制裕量', { unit: 'A', decimals: 1, importance: 'advanced', tooltip: 'Headroom above the current limit before a hard over-current trip. Default 8 A is fine for most setups.' }),
          f('axis{n}.motor.config.resistance_calib_max_voltage', '电阻校准最大电压', { unit: 'V', decimals: 1, importance: 'advanced', tooltip: 'Maximum voltage used while measuring phase resistance. Must be below ~half the bus voltage.' }),
        ],
      },
      {
        group: 'Inverter Thermal',
        fields: [
          f('axis{n}.motor.config.inverter_temp_limit_lower', '逆变器温度下限', { unit: '°C', decimals: 0, importance: 'advanced', tooltip: 'Temperature where current starts derating to protect the FETs (default ~100 °C).' }),
          f('axis{n}.motor.config.inverter_temp_limit_upper', '逆变器温度上限', { unit: '°C', decimals: 0, importance: 'advanced', tooltip: 'Temperature where the inverter shuts down completely (default ~120 °C).' }),
        ],
      },
    ],
  },

  encoder: {
    axisScoped: true,
    groups: [
      {
        title: '编码器',
        fields: [
          f('axis{n}.encoder.config.mode', '编码器类型', { kind: 'enum', enumName: 'ODrive.Encoder.Mode', tooltip: 'Incremental (ABZ), Hall, SinCos or SPI absolute.' }),
          f('axis{n}.encoder.config.cpr', 'CPR（每圈计数）', { unit: 'counts', decimals: 0, step: 1, tooltip: 'Encoder counts per mechanical revolution. Hall: pole_pairs × 6.' }),
          f('axis{n}.encoder.config.bandwidth', '带宽', { unit: 'Hz', decimals: 0, step: 10, tooltip: 'Encoder estimator bandwidth.' }),
          f('axis{n}.encoder.config.direction', '方向', { kind: 'integer', decimals: 0, step: 1, tooltip: '+1 or -1; set by calibration.' }),
        ],
      },
      {
        title: '校准',
        fields: [
          f('axis{n}.encoder.config.use_index', '使用 Index', { kind: 'boolean', tooltip: 'Enable if your encoder has a Z/index pulse.' }),
          f('axis{n}.encoder.config.calib_range', '校准误差范围', { unit: 'rad', decimals: 4, step: 0.001, importance: 'advanced', tooltip: 'Allowed CPR error during encoder calibration. Increase if calibration reports CPR-mismatch errors.' }),
          f('axis{n}.encoder.config.calib_scan_distance', '校准扫描距离', { decimals: 0, step: 1, importance: 'advanced', tooltip: 'Electrical distance (rad) the motor turns while scanning for direction/offset. Default 16π.' }),
          f('axis{n}.encoder.config.calib_scan_omega', '校准扫描电角速度', { unit: 'rad/s', decimals: 3, importance: 'advanced', tooltip: 'Speed of the encoder calibration scan. Lower if the motor jerks during calibration.' }),
          f('axis{n}.encoder.config.pre_calibrated', '已完成预校准', { kind: 'boolean', tooltip: 'Skip encoder offset calibration on startup. Set after a successful calibration.' }),
        ],
      },
    ],
    advanced: [
      {
        group: 'Quick Settings',
        fields: [
          f('axis{n}.encoder.config.enable_phase_interpolation', '相位插值', { kind: 'boolean', importance: 'advanced', tooltip: 'Improve resolution using motor phase information.' }),
          f('axis{n}.encoder.config.ignore_illegal_hall_state', '忽略非法霍尔状态', { kind: 'boolean', importance: 'advanced', tooltip: 'Tolerate invalid Hall states (noisy sensors).' }),
          f('axis{n}.encoder.config.hall_polarity', '霍尔极性', { kind: 'integer', decimals: 0, importance: 'advanced', tooltip: 'Hall sensor wiring polarity; set automatically by Hall polarity calibration.' }),
        ],
      },
      {
        group: 'Index',
        fields: [
          f('axis{n}.encoder.config.use_index_offset', '使用 Index 偏置', { kind: 'boolean', importance: 'advanced', tooltip: 'Apply a fixed offset to the index pulse position.' }),
          f('axis{n}.encoder.config.find_idx_on_lockin_only', '仅在 Lock-in 时寻找 Index', { kind: 'boolean', importance: 'advanced', tooltip: 'Only search for the index pulse during the lock-in spin, not during normal operation.' }),
          f('axis{n}.encoder.config.index_offset', 'Index 偏置', { decimals: 4, importance: 'advanced', tooltip: 'Angle (rad) between the index pulse and the rotor zero, when Use Index Offset is enabled.' }),
        ],
      },
    ],
  },

  control: {
    axisScoped: true,
    groups: [
      {
        title: '控制模式',
        fields: [
          f('axis{n}.controller.config.control_mode', '控制模式', { kind: 'enum', enumName: 'ODrive.Controller.ControlMode', tooltip: 'What the controller regulates: voltage, torque, velocity or position.' }),
          f('axis{n}.controller.config.input_mode', '输入模式', { kind: 'enum', enumName: 'ODrive.Controller.InputMode', tooltip: 'How input commands are shaped before reaching the controller.' }),
        ],
      },
      {
        title: 'PID 增益',
        fields: [
          f('axis{n}.controller.config.pos_gain', '位置环增益', { unit: '(turns/s)/turn', decimals: 3, step: 0.1, gain: 'posGain', tooltip: 'Proportional gain for position control.' }),
          f('axis{n}.controller.config.vel_gain', '速度环增益', { unit: 'Nm/(turns/s)', decimals: 6, step: 0.001, gain: 'velGain', tooltip: 'Torque per velocity error.' }),
          f('axis{n}.controller.config.vel_integrator_gain', '速度环积分增益', { unit: 'Nm·s/(turns/s)', decimals: 6, step: 0.001, gain: 'velIntegratorGain', tooltip: 'Integral gain; removes steady-state velocity error.' }),
        ],
      },
      {
        title: '限幅',
        fields: [
          f('axis{n}.controller.config.vel_limit', '速度限制', { unit: 'turns/s', decimals: 2, step: 1, velocity: true, tooltip: 'Maximum allowed velocity. Start conservative (e.g. 5–20 turns/s) and raise once tuned.' }),
          f('axis{n}.controller.config.vel_ramp_rate', '速度斜坡速率', { unit: 'turns/s²', decimals: 2, step: 1, velocity: true, tooltip: 'Maximum rate of change of velocity setpoint.' }),
          f('axis{n}.controller.config.torque_ramp_rate', '转矩斜坡速率', { unit: 'Nm/s', decimals: 4, step: 0.01, tooltip: 'Maximum rate of change of torque setpoint.' }),
        ],
      },
    ],
    advanced: [
      {
        group: 'Behaviour',
        fields: [
          f('axis{n}.controller.config.circular_setpoints', '循环位置给定', { kind: 'boolean', importance: 'advanced', tooltip: 'For continuous-rotation position control.' }),
          f('axis{n}.controller.config.inertia', '系统惯量', { unit: 'Nm/(turns/s²)', decimals: 4, importance: 'advanced', tooltip: 'Feed-forward torque per unit acceleration. Leave 0 unless tuning aggressive motion.' }),
          f('axis{n}.controller.config.input_filter_bandwidth', '输入滤波带宽', { unit: 'Hz', decimals: 1, importance: 'advanced', tooltip: 'Smoothing of position/velocity setpoints (used by filtered input modes). Higher = snappier.' }),
          f('axis{n}.controller.config.vel_integrator_limit', '速度积分限幅', { decimals: 2, importance: 'advanced', tooltip: 'Clamp on the velocity integrator to prevent wind-up. 0 = unlimited.' }),
        ],
      },
      {
        group: 'Error Detection',
        fields: [
          f('axis{n}.controller.config.enable_overspeed_error', '启用超速错误', { kind: 'boolean', importance: 'advanced', tooltip: 'Fault if velocity exceeds 1.2× the velocity limit. Recommended on.' }),
          f('axis{n}.controller.config.enable_vel_limit', '启用速度限制', { kind: 'boolean', importance: 'advanced', tooltip: 'Actively clamp velocity to the limit instead of only faulting.' }),
        ],
      },
    ],
  },

  interface: {
    axisScoped: true,
    groups: [
      {
        title: 'CAN 总线',
        fields: [
          f('axis{n}.config.can.node_id', 'CAN 节点 ID', { kind: 'integer', decimals: 0, step: 1, min: 0, max: 127, tooltip: 'Unique node ID for this axis on the CAN bus.' }),
          f('axis{n}.config.can.heartbeat_rate_ms', '心跳速率', { kind: 'integer', unit: 'ms', decimals: 0, step: 10, min: 0, tooltip: 'How often the axis broadcasts a heartbeat (0 to disable).' }),
        ],
      },
      {
        title: '安全',
        fields: [
          f('axis{n}.config.enable_watchdog', '启用看门狗', { kind: 'boolean', tooltip: 'Disable the motor if no command is received within the timeout.' }),
          f('axis{n}.config.watchdog_timeout', '看门狗超时', { unit: 's', decimals: 1, step: 0.1, tooltip: 'Timeout before the watchdog trips.' }),
          f('axis{n}.config.enable_step_dir', '启用 Step/Dir', { kind: 'boolean', tooltip: 'Use GPIO step/direction input (stepper replacement). Conflicts with UART A.' }),
          f('axis{n}.config.enable_sensorless_mode', '启用无感模式', { kind: 'boolean', tooltip: 'Run without an encoder (requires good motor parameters).' }),
        ],
      },
    ],
    advanced: [
      {
        group: 'UART',
        fields: [
          f('config.enable_uart_a', '启用 UART A（GPIO1/2）', { kind: 'boolean', importance: 'advanced', global: true, tooltip: 'Enable the UART serial interface on GPIO1/2. Conflicts with step/dir on those pins.' }),
          f('config.uart_a_baudrate', 'UART A 波特率', { kind: 'integer', decimals: 0, importance: 'advanced', global: true, tooltip: 'Serial speed for UART A (e.g. 115200). Must match the connected host.' }),
        ],
      },
      {
        group: 'Step/Direction',
        fields: [
          f('axis{n}.config.step_dir_always_on', 'Step/Dir 始终保持', { kind: 'boolean', importance: 'advanced', tooltip: 'Keep step/direction input active even when the axis is idle.' }),
        ],
      },
    ],
  },
}

/**
 * Map a 0.5.x template path to the equivalent for the given firmware line.
 * 0.6.x moved motor config under `axis{n}.config.motor.*`.
 */
export function resolvePath(path, fwLine) {
  if (fwLine === 6) {
    return path.replace('axis{n}.motor.config.', 'axis{n}.config.motor.')
  }
  return path
}

/** Flatten all fields of a step (groups + advanced) into one list. */
export function stepFields(stepId) {
  const def = SCHEMA[stepId]
  if (!def) return []
  const fromGroups = def.groups.flatMap((g) => g.fields)
  const fromAdvanced = (def.advanced || []).flatMap((g) => g.fields)
  return [...fromGroups, ...fromAdvanced]
}

/** All template paths referenced by a step, mapped for the firmware line. */
export function stepPaths(stepId, fwLine) {
  return stepFields(stepId).map((field) => resolvePath(field.path, fwLine))
}
