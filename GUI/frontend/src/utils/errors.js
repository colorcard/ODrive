import { LIVE } from './paths'
import { toNumber, valueOf } from './format'

// Axis state table for firmware 0.5.x.
export const AXIS_STATES = {
  0: { label: '未定义', tone: 'neutral', text: '轴尚未进入任何状态。' },
  1: { label: '空闲', tone: 'neutral', text: '轴为空闲。接线前请切断直流电源。' },
  2: { label: '启动序列', tone: 'info', text: '按配置执行上电校准/寻找索引。' },
  3: { label: '完整校准', tone: 'warn', text: '依次执行电机校准和编码器偏置校准，电机会转动。' },
  4: { label: '电机校准', tone: 'warn', text: '正在测量相电阻与相电感，电机会轻微转动。' },
  5: { label: '无感控制', tone: 'info', text: '无编码器闭环，仅适合高速风机类负载。' },
  6: { label: '索引搜索', tone: 'warn', text: '正在寻找编码器 Z 相。' },
  7: { label: '编码器偏置校准', tone: 'warn', text: '电机会缓慢正反转动以对齐电角度。' },
  8: { label: '闭环运行', tone: 'ok', text: '电机已使能，正在跟踪控制目标。' },
  9: { label: '锁定旋转', tone: 'warn', text: '校准期间的强制旋转。' },
  10: { label: '编码器方向检测', tone: 'warn', text: '正在检测编码器计数方向。' },
  11: { label: '回零', tone: 'warn', text: '正在寻找限位开关零点。' },
  12: { label: '霍尔极性校准', tone: 'warn', text: '正在校准霍尔传感器极性。' },
  13: { label: '霍尔相位校准', tone: 'warn', text: '正在校准霍尔相位。' },
  14: { label: '齿槽转矩校准', tone: 'warn', text: '正在测量齿槽转矩前馈表。' },
}

export function describeAxisState(state) {
  return AXIS_STATES[state] || {
    label: `状态 ${state ?? '—'}`,
    tone: 'neutral',
    text: '未知状态。',
  }
}

const MOTOR_ERRORS = {
  0: ['PHASE_RESISTANCE_OUT_OF_RANGE', '相电阻超出范围', '校准得到的相电阻无效。检查三相线连接，或恢复确认的电机参数。'],
  1: ['PHASE_INDUCTANCE_OUT_OF_RANGE', '相电感超出范围', '校准得到的相电感无效（可能是 Infinity）。常见原因是电感测试电压过高、相线松动或电源限流。'],
  2: ['ADC_FAILED', '电流采样 ADC 故障', '栅极驱动或电流采样异常；断电重启，仍报错则检查硬件。'],
  3: ['DRV_FAULT', 'DRV8301 栅极驱动故障', '驱动芯片报故障：过流、欠压、过温或短路。断电检查相线与电源。'],
  4: ['CONTROL_DEADLINE_MISSED', '控制周期超时', '控制循环未按时完成，通常与固件/中断负载有关；重启后观察。'],
  5: ['NOT_IMPLEMENTED_MOTOR_TYPE', '电机类型不支持', 'motor_type 与该固件不兼容。'],
  6: ['BRAKE_CURRENT_OUT_OF_RANGE', '制动电流超范围', '刹车电阻/回馈电流配置不合理。'],
  7: ['MODULATION_MAGNITUDE', '调制幅度超限', '母线电压不足或转速过高，无法合成目标电压。降低转速或提高母线电压。'],
  8: ['BRAKE_DEADTIME_VIOLATION', '制动死区违规', '制动管控制异常；断电重启，检查硬件。'],
  9: ['UNEXPECTED_TIMER_CALLBACK', '定时器回调异常', '固件时序异常；重启并检查固件版本。'],
  10: ['CURRENT_SENSE_SATURATION', '电流采样饱和', '实际电流远超量程。降低 current_lim 或用 25A/50A 电流范围。'],
  12: ['CURRENT_LIMIT_VIOLATION', '相电流超过安全限值', '电流超过 current_lim + margin。常见于电机校准电感测试、堵转或增益过大。'],
  13: ['BRAKE_DUTY_CYCLE_NAN', '制动占空比无效', '制动电阻参数错误或硬件未接。'],
  14: ['DC_BUS_OVER_REGEN_CURRENT', '回馈电流过大', '减速太快或没有制动电阻。降低减速度，或接 2Ω 制动电阻并启用。'],
  15: ['DC_BUS_OVER_CURRENT', '母线过流', '电源/母线电流过大或短路。立即断电检查。'],
  16: ['MODULATION_IS_NAN', '调制输出为 NaN', '控制参数或校准值非法（例如 L=Infinity）。恢复有效参数。'],
  17: ['MOTOR_THERMISTOR_OVER_TEMP', '电机过温', '电机温度超过上限；降低负载并等待冷却。'],
  18: ['FET_THERMISTOR_OVER_TEMP', '驱动板过温', 'FET 温度超过上限；改善散热并降低电流。'],
  19: ['TIMER_UPDATE_MISSED', '定时器更新丢失', '固件时序异常；重启观察。'],
  20: ['CURRENT_MEASUREMENT_UNAVAILABLE', '电流采样不可用', '检查 DRV8301、采样电阻和供电。'],
  21: ['CONTROLLER_FAILED', '电机侧控制器故障', '通常由其他电机错误级联触发，先解决底层错误。'],
  22: ['I_BUS_OUT_OF_RANGE', '母线电流超范围', '检查电流采样偏置或硬件。'],
  23: ['BRAKE_RESISTOR_DISARMED', '制动电阻未就绪', '启用了制动电阻但未接或参数错误。'],
  24: ['SYSTEM_LEVEL', '系统级故障', '电机子系统中的系统级错误，查看其他错误位。'],
  25: ['BAD_TIMING', '控制时序异常', '固件/中断时序问题；重启。'],
  26: ['UNKNOWN_PHASE_ESTIMATE', '相位估计无效', '编码器校准/状态异常，先做编码器偏置校准。'],
  27: ['UNKNOWN_PHASE_VEL', '相位速度无效', '编码器信号异常或校准丢失。'],
  28: ['UNKNOWN_TORQUE', '转矩给定无效', '通常是断使能或控制器停机后的伴随位；若单独出现，再检查控制链。'],
  29: ['UNKNOWN_CURRENT_COMMAND', '电流指令无效', '通常是断使能或控制器停机后的伴随位；先处理其他根因。'],
  30: ['UNKNOWN_CURRENT_MEASUREMENT', '电流测量无效', '检查电流采样与驱动供电。'],
  31: ['UNKNOWN_VBUS_VOLTAGE', '母线电压无效', '检查 DC 电源与电压采样。'],
  32: ['UNKNOWN_VOLTAGE_COMMAND', '电压指令无效', '通常是断使能后的伴随位；若持续出现，再检查 FOC 状态与母线采样。'],
  33: ['UNKNOWN_GAINS', '电流环增益无效', '相电阻/电感无效会导致增益非法。恢复确认参数或重新校准。'],
  34: ['CONTROLLER_INITIALIZING', '控制器初始化中', '等待初始化完成；若持续存在，断电重启。'],
  35: ['UNBALANCED_PHASES', '三相不平衡', '检查 U/V/W 接线与电机绕组。'],
}

const ENCODER_ERRORS = {
  0: ['UNSTABLE_GAIN', '编码器增益不稳定', '检查磁铁偏心、间隙与编码器供电。'],
  1: ['CPR_POLEPAIRS_MISMATCH', 'CPR 与极对数不匹配', '确认 cpr=16384、pole_pairs=7；检查磁铁是否打滑。'],
  2: ['NO_RESPONSE', '编码器无响应', '检查 5V/GND/A/B 接线和编码器是否插在 J4。'],
  3: ['UNSUPPORTED_ENCODER_MODE', '编码器模式不支持', 'MKS FocEncoder 是 ABZ，应使用增量模式。'],
  4: ['ILLEGAL_HALL_STATE', '霍尔状态非法', '检查霍尔接线；增量编码器一般不会出现。'],
  5: ['INDEX_NOT_FOUND_YET', '尚未找到索引', '未接 Z 相时属正常；不要启用 use_index。'],
  6: ['ABS_SPI_TIMEOUT', 'SPI 编码器超时', '本编码器不是 SPI 型号，不应启用 SPI 模式。'],
  7: ['ABS_SPI_COM_FAIL', 'SPI 编码器通信失败', '检查 SPI 接线或改用增量模式。'],
  8: ['ABS_SPI_NOT_READY', 'SPI 编码器未就绪', '等待上电或检查编码器供电。'],
  9: ['HALL_NOT_CALIBRATED_YET', '霍尔未校准', '先完成霍尔校准；增量编码器一般不会出现。'],
}

const CONTROLLER_ERRORS = {
  0: ['OVERSPEED', '超过速度限制', '实际转速超过 vel_limit × vel_limit_tolerance。速度模式下目标不要贴近上限；位置模式降低轨迹速度/加速度。'],
  1: ['INVALID_INPUT_MODE', '输入模式无效', '检查 control_mode 与 input_mode 组合。'],
  2: ['UNSTABLE_GAIN', '控制增益不稳定', '降低 pos_gain / vel_gain，先确认机械刚性。'],
  3: ['INVALID_MIRROR_AXIS', '镜像轴无效', '检查镜像轴配置。'],
  4: ['INVALID_LOAD_ENCODER', '负载编码器无效', '本配置未使用负载编码器。'],
  5: ['INVALID_ESTIMATE', '状态估计无效', '编码器未就绪或信号异常。'],
  6: ['INVALID_CIRCULAR_RANGE', '圆周范围无效', '检查 circular_setpoints 配置。'],
  7: ['SPINOUT_DETECTED', '检测到失控自转', '立即停止，检查编码器方向、磁铁与增益。'],
}

const AXIS_ERRORS = {
  0: ['INVALID_STATE', '状态无效', '当前状态下不允许该操作；先回到空闲。'],
  1: ['DC_BUS_UNDER_VOLTAGE', '母线欠压', '电源限流、电压跌落或线损。提高电源限流或检查接线。'],
  2: ['DC_BUS_OVER_VOLTAGE', '母线过压', '回馈能量过高。降低减速度，或接制动电阻并启用。'],
  3: ['CURRENT_MEASUREMENT_TIMEOUT', '电流采样超时', '检查 DRV8301 与电流采样；断电重启。'],
  4: ['BRAKE_RESISTOR_DISARMED', '制动电阻未就绪', '未接制动电阻时请保持 enable_brake_resistor=False。'],
  5: ['MOTOR_DISARMED', '电机已断开使能', '常见于保护触发；查看电机错误详情。'],
  6: ['MOTOR_FAILED', '电机子系统故障', '查看电机错误位，通常是校准值无效或电流超限。'],
  7: ['SENSORLESS_ESTIMATOR_FAILED', '无感估计器故障', '本配置使用编码器，不应进入无感模式。'],
  8: ['ENCODER_FAILED', '编码器子系统故障', '查看编码器错误位，检查接线/磁铁/CPR。'],
  9: ['CONTROLLER_FAILED', '控制器子系统故障', '查看控制器错误位。'],
  10: ['POS_CTRL_DURING_SENSORLESS', '无感模式下使用位置控制', '无感模式不支持位置控制。'],
  11: ['WATCHDOG_TIMER_EXPIRED', '看门狗超时', '通信或控制循环卡死；重启。'],
  12: ['MIN_ENDSTOP_PRESSED', '最小限位触发', '检查限位开关或回零配置。'],
  13: ['MAX_ENDSTOP_PRESSED', '最大限位触发', '检查限位开关或回零配置。'],
  14: ['ESTOP_REQUESTED', '急停已触发', '清除急停原因后重新使能。'],
  17: ['HOMING_WITHOUT_ENDSTOP', '回零缺少限位开关', '配置限位开关或改用索引回零。'],
  18: ['OVER_TEMP', '温度过高', '降低负载并改善散热。'],
  19: ['UNKNOWN_POSITION', '位置未知', '没有索引时上电后需要先做编码器偏置校准。'],
}

function readErrorBits(rawValue, table, system) {
  const raw = toNumber(rawValue)
  if (!raw) return []
  const out = []
  let value
  try {
    value = BigInt(Math.trunc(raw))
  } catch {
    return []
  }
  for (const [bit, entry] of Object.entries(table)) {
    if (value & (1n << BigInt(bit))) {
      out.push({
        system,
        bit: Number(bit),
        name: entry[0],
        label: entry[1],
        hint: entry[2],
      })
    }
  }
  if (out.length === 0) {
    out.push({
      system,
      bit: null,
      name: 'UNKNOWN',
      label: `未知错误位 0x${Math.trunc(raw).toString(16)}`,
      hint: '固件返回了本界面未收录的错误位，请记录原始值并查阅固件错误定义。',
    })
  }
  return out
}

export function decodeErrors(telemetry) {
  const groups = [
    { key: 'device', title: '板卡', path: LIVE.deviceError, table: {} },
    { key: 'axis', title: '轴', path: LIVE.axisError, table: AXIS_ERRORS },
    { key: 'motor', title: '电机', path: LIVE.motorError, table: MOTOR_ERRORS },
    { key: 'encoder', title: '编码器', path: LIVE.encoderError, table: ENCODER_ERRORS },
    { key: 'controller', title: '控制器', path: LIVE.controllerError, table: CONTROLLER_ERRORS },
  ]
  const list = []
  const summary = groups.map((group) => {
    const raw = toNumber(valueOf(telemetry, group.path))
    const errors = raw ? readErrorBits(raw, group.table, group.title) : []
    list.push(...errors)
    return { ...group, raw, errors }
  })
  const priority = (error) => error.name === 'OVERSPEED' ? 0 : 1
  const related = new Set(['MOTOR_FAILED', 'CONTROLLER_FAILED', 'ENCODER_FAILED', 'UNKNOWN_TORQUE',
    'UNKNOWN_VOLTAGE_COMMAND', 'UNKNOWN_CURRENT_COMMAND'])
  const hasPrimary = list.some((error) => !related.has(error.name))
  const sorted = list.map((error) => ({ ...error, secondary: hasPrimary && related.has(error.name) }))
    .sort((a, b) => Number(a.secondary) - Number(b.secondary) || priority(a) - priority(b))
  return { list: sorted, summary, total: list.length }
}

export function formatErrorValue(telemetry, path) {
  const raw = toNumber(valueOf(telemetry, path))
  if (raw === null) return '—'
  return raw === 0 ? '0' : `0x${Math.trunc(raw).toString(16)}`
}
