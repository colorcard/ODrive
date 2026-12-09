import { toNumber, valueOf } from './format'
import { describeAxisState } from './errors'
import { LIVE } from './paths'

export const MODE_LABELS = { 1: '转矩控制', 2: '速度控制', 3: '位置控制' }
export const ERROR_PATHS = [LIVE.deviceError, LIVE.axisError, LIVE.motorError, LIVE.encoderError, LIVE.controllerError]

export function benchState(telemetry, status, fresh) {
  const get = (path) => toNumber(valueOf(telemetry, path))
  const finite = (path) => Number.isFinite(get(path))
  const state = get(LIVE.state)
  const armed = get(LIVE.armed)
  const online = status === 'online' && fresh && state !== null && armed !== null
  const faults = ERROR_PATHS.map(get)
  const faulted = faults.some((value) => value !== null && value !== 0)
  const protectionReady = online && faults.every((value) => value === 0)
  const motorReady = get(LIVE.motorCalibrated) === 1
    && finite(LIVE.phaseResistance) && get(LIVE.phaseResistance) > 0
    && finite(LIVE.phaseInductance) && get(LIVE.phaseInductance) > 0
  const encoderReady = get(LIVE.encoderReady) === 1 && finite(LIVE.pos)
  const vbus = get(LIVE.vbus)
  const powerReady = [LIVE.vbus, LIVE.undervoltage, LIVE.overvoltage].every(finite)
    && get(LIVE.overvoltage) <= 18
    && vbus > get(LIVE.undervoltage) && vbus < Math.min(get(LIVE.overvoltage), 16.8)
  const idle = online && state === 1 && armed === 0
  const running = online && state === 8 && armed === 1
  const calibrating = online && [2, 3, 4, 6, 7, 9, 10, 11, 12, 13, 14].includes(state)
  const reason = !online ? '等待新鲜的设备状态'
    : !protectionReady ? (faulted ? '有锁存故障，请先检查并清除' : '错误状态未知')
      : !powerReady ? '母线电压或保护阈值未就绪'
        : !motorReady ? '电机校准值无效'
          : !encoderReady ? '编码器偏置未就绪'
            : ''
  const actual = !online ? { label: '状态未知', tone: 'warn', text: '等待设备遥测更新。' }
    : faulted ? { label: '故障锁存', tone: 'danger', text: reason }
      : describeAxisState(state)
  const stage = !online ? 'unknown' : faulted ? 'fault' : calibrating ? 'calibrating'
    : armed === 1 ? 'armed' : idle ? 'idle' : 'unknown'
  return {
    ...actual, stage, online, idle, armed, running, calibrating, faulted, protectionReady, powerReady, motorReady, encoderReady,
    mode: get(LIVE.controlMode), inputMode: get(LIVE.inputMode), reason,
    canArm: idle && !reason, canMove: running && !reason,
  }
}
