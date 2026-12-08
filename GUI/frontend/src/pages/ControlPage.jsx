import { useCallback, useEffect, useRef, useState } from 'react'
import {
  AlertTriangle,
  ArrowLeftRight,
  Crosshair,
  Gauge,
  MoveHorizontal,
  Play,
  RefreshCw,
  RotateCcw,
  ShieldAlert,
  Square,
  Wrench,
  Zap,
} from 'lucide-react'
import { useDevice } from '../hooks/useDevice'
import { Badge, Button, Card, ConfirmDialog, useToast } from '../components/ui'
import { CONFIRMED_BASELINE, SAFE_MOTOR_CALIBRATION } from '../utils/defaults'
import { LIVE } from '../utils/paths'
import { fmt, toInputText, toNumber, valueOf } from '../utils/format'
import { describeAxisState } from '../utils/errors'

const TABS = [
  { id: 'position', label: '位置控制', mode: 3, inputMode: 5 },
  { id: 'velocity', label: '速度控制', mode: 2, inputMode: 1 },
  { id: 'torque', label: '转矩控制', mode: 1, inputMode: 1 },
]

const READ_PATHS = [
  'axis0.controller.config.pos_gain',
  'axis0.controller.config.vel_gain',
  'axis0.controller.config.vel_integrator_gain',
  'axis0.controller.config.vel_limit',
  'axis0.motor.config.current_lim',
  'axis0.motor.config.torque_constant',
  'axis0.trap_traj.config.vel_limit',
  'axis0.trap_traj.config.accel_limit',
  'axis0.trap_traj.config.decel_limit',
  'axis0.controller.input_pos',
  'axis0.controller.input_vel',
  'axis0.controller.input_torque',
  'axis0.motor.config.phase_resistance',
  'axis0.motor.config.phase_inductance',
]

const INITIAL = {
  pos_gain: '280',
  vel_gain: '0.005',
  vel_integrator_gain: '0.001',
  vel_limit: '2.0',
  current_lim: '1.0',
  torque_constant: '0.008439',
  traj_vel: '0.2',
  traj_accel: '0.1',
  traj_decel: '0.1',
}

function SimpleField({ label, value, unit, onChange, step = 'any', hint, disabled }) {
  return (
    <label className="field">
      <span className="field-label">{label}</span>
      <span className="input-wrap">
        <input
          className="input"
          type="number"
          step={step}
          value={value}
          onChange={(event) => onChange(event.target.value)}
          disabled={disabled}
        />
        {unit && <span className="input-unit">{unit}</span>}
      </span>
      {hint && <span className="field-hint">{hint}</span>}
    </label>
  )
}

export default function ControlPage({ onNavigate }) {
  const { telemetry, status, read, write, command } = useDevice()
  const notify = useToast()
  const [tab, setTab] = useState('position')
  const [params, setParams] = useState(INITIAL)
  const [target, setTarget] = useState('0')
  const [velocityTarget, setVelocityTarget] = useState('0.2')
  const [torqueTarget, setTorqueTarget] = useState('0')
  const [step, setStep] = useState('0.1')
  const [busy, setBusy] = useState(false)
  const [confirmType, setConfirmType] = useState(null)
  const loadedRef = useRef(false)
  const previousStateRef = useRef(null)

  const live = {
    state: toNumber(valueOf(telemetry, LIVE.state)),
    pos: toNumber(valueOf(telemetry, LIVE.pos)),
    vel: toNumber(valueOf(telemetry, LIVE.vel)),
    iq: toNumber(valueOf(telemetry, LIVE.iq)),
    velLimit: toNumber(valueOf(telemetry, LIVE.velLimit)),
    currentLim: toNumber(valueOf(telemetry, LIVE.currentLim)),
    encoderReady: Boolean(toNumber(valueOf(telemetry, LIVE.encoderReady))),
    motorCalibrated: Boolean(toNumber(valueOf(telemetry, LIVE.motorCalibrated))),
    phaseResistance: toNumber(valueOf(telemetry, LIVE.phaseResistance)),
    phaseInductance: toNumber(valueOf(telemetry, LIVE.phaseInductance)),
  }
  const stateInfo = describeAxisState(live.state)
  const running = live.state === 8
  const inductionInvalid =
    !live.phaseInductance ||
    !Number.isFinite(live.phaseInductance) ||
    live.phaseInductance <= 0
  const torqueConstant = toNumber(params.torque_constant) ?? 0.008439
  const maxTorque = (toNumber(params.current_lim) ?? 1) * torqueConstant

  const applyReadValues = useCallback((values) => {
    setParams((prev) => ({
      ...prev,
      pos_gain: toInputText(values['axis0.controller.config.pos_gain'] ?? prev.pos_gain),
      vel_gain: toInputText(values['axis0.controller.config.vel_gain'] ?? prev.vel_gain),
      vel_integrator_gain: toInputText(
        values['axis0.controller.config.vel_integrator_gain'] ?? prev.vel_integrator_gain,
      ),
      vel_limit: toInputText(values['axis0.controller.config.vel_limit'] ?? prev.vel_limit),
      current_lim: toInputText(values['axis0.motor.config.current_lim'] ?? prev.current_lim),
      torque_constant: toInputText(
        values['axis0.motor.config.torque_constant'] ?? prev.torque_constant,
      ),
      traj_vel: toInputText(values['axis0.trap_traj.config.vel_limit'] ?? prev.traj_vel),
      traj_accel: toInputText(values['axis0.trap_traj.config.accel_limit'] ?? prev.traj_accel),
      traj_decel: toInputText(values['axis0.trap_traj.config.decel_limit'] ?? prev.traj_decel),
    }))
    if (values['axis0.controller.input_pos'] !== undefined) {
      setTarget(toInputText(values['axis0.controller.input_pos']))
    }
    if (values['axis0.controller.input_vel'] !== undefined) {
      setVelocityTarget(toInputText(values['axis0.controller.input_vel']))
    }
    if (values['axis0.controller.input_torque'] !== undefined) {
      setTorqueTarget(toInputText(values['axis0.controller.input_torque']))
    }
  }, [])

  const refresh = useCallback(async () => {
    try {
      const values = await read(READ_PATHS)
      applyReadValues(values)
      loadedRef.current = true
    } catch (err) {
      notify({ title: '读取控制参数失败', message: err?.message || String(err), tone: 'error' })
    }
  }, [read, applyReadValues, notify])

  useEffect(() => {
    if (status !== 'online' || loadedRef.current) return
    const timer = setTimeout(() => refresh(), 500)
    return () => clearTimeout(timer)
  }, [status, refresh])

  useEffect(() => {
    const previous = previousStateRef.current
    previousStateRef.current = live.state
    if (previous === 4 && live.state === 1) {
      notify({
        title: live.motorCalibrated ? '电机校准结束' : '电机校准未成功',
        message: live.motorCalibrated
          ? '检查相电阻/相电感是否有效，然后恢复确认基线并保存到 Flash。'
          : '查看错误与历史校准值；不要直接进入闭环。',
        tone: live.motorCalibrated ? 'ok' : 'error',
      })
    }
  }, [live.state, live.motorCalibrated, notify])

  const num = (key, label) => {
    const value = Number(params[key])
    if (!Number.isFinite(value)) throw new Error(`${label} 不是有效数字`)
    return value
  }

  const controllerWrites = () => {
    const tabInfo = TABS.find((item) => item.id === tab)
    const writes = [
      { path: 'axis0.controller.config.control_mode', value: tabInfo.mode },
      { path: 'axis0.controller.config.input_mode', value: tabInfo.inputMode },
      { path: 'axis0.controller.config.pos_gain', value: num('pos_gain', '位置增益') },
      { path: 'axis0.controller.config.vel_gain', value: num('vel_gain', '速度增益') },
      {
        path: 'axis0.controller.config.vel_integrator_gain',
        value: num('vel_integrator_gain', '速度积分增益'),
      },
      { path: 'axis0.controller.config.vel_limit', value: num('vel_limit', '速度上限') },
      { path: 'axis0.motor.config.current_lim', value: num('current_lim', '电流限制') },
      { path: 'axis0.trap_traj.config.vel_limit', value: num('traj_vel', '轨迹速度') },
      { path: 'axis0.trap_traj.config.accel_limit', value: num('traj_accel', '轨迹加速度') },
      { path: 'axis0.trap_traj.config.decel_limit', value: num('traj_decel', '轨迹减速度') },
    ]
    return writes
  }

  const applyOnly = async () => {
    setBusy(true)
    try {
      const results = await write(controllerWrites(), '应用控制参数')
      const failed = results.find((item) => item.status !== 'ok')
      if (failed) throw new Error(`${failed.path}: ${failed.error}`)
      notify({ title: '控制参数已应用', message: '尚未使能电机。', tone: 'ok' })
    } catch (err) {
      notify({ title: '应用失败', message: err?.message || String(err), tone: 'error' })
    } finally {
      setBusy(false)
    }
  }

  const ensureClosedLoop = async () => {
    if (!live.encoderReady) {
      throw new Error('编码器未就绪，先做编码器偏置校准（总览页或本页维护区）')
    }
    if (!live.motorCalibrated || inductionInvalid) {
      throw new Error('电机校准无效：相电感不是有效数值。先恢复确认基线，不要直接进闭环')
    }
    if (status !== 'online') throw new Error('设备未连接')
    if (![1, 8].includes(live.state)) {
      throw new Error('轴正在校准或处于其他状态，先停止并回到空闲再操作')
    }

    const prep = controllerWrites()
    if (tab === 'position') {
      prep.push({ path: 'axis0.controller.input_pos', value: live.pos ?? 0 })
    } else if (tab === 'velocity') {
      prep.push({ path: 'axis0.controller.input_vel', value: 0 })
    } else {
      prep.push({ path: 'axis0.controller.input_torque', value: 0 })
    }
    if (!running) {
      prep.push({ path: 'axis0.requested_state', value: 8 })
    }
    const results = await write(prep, '准备闭环')
    const failed = results.find((item) => item.status !== 'ok')
    if (failed) throw new Error(`${failed.path}: ${failed.error}`)
    if (!running) await new Promise((resolve) => setTimeout(resolve, 350))
  }

  const moveTo = async () => {
    setBusy(true)
    try {
      const position = Number(target)
      if (!Number.isFinite(position)) throw new Error('目标位置不是有效数字')
      if (Math.abs(position - (live.pos ?? 0)) > 100) throw new Error('目标位置与当前位置相差过大')
      await ensureClosedLoop()
      await write([{ path: 'axis0.controller.input_pos', value: position }], '移动到目标')
      notify({
        title: '已发送位置目标',
        message: `${fmt(position, 4)} turn（当前 ${fmt(live.pos, 4)} turn）`,
        tone: 'ok',
      })
    } catch (err) {
      notify({ title: '运动失败', message: err?.message || String(err), tone: 'error' })
    } finally {
      setBusy(false)
    }
  }

  const moveRelative = async (delta) => {
    setBusy(true)
    try {
      await ensureClosedLoop()
      await command('axis0.controller.move_incremental', [delta, false])
      notify({
        title: '已发送相对移动',
        message: `${delta > 0 ? '+' : ''}${delta} turn`,
        tone: 'ok',
      })
    } catch (err) {
      notify({ title: '相对移动失败', message: err?.message || String(err), tone: 'error' })
    } finally {
      setBusy(false)
    }
  }

  const startVelocity = async () => {
    setBusy(true)
    try {
      const value = Number(velocityTarget)
      if (!Number.isFinite(value)) throw new Error('目标速度不是有效数字')
      const limit = toNumber(params.vel_limit) ?? 2
      if (Math.abs(value) > limit * 0.8) {
        throw new Error(
          `速度模式建议目标不超过速度上限的 80%（当前上限 ${fmt(limit, 2)} turn/s，` +
            `请把目标降到 ${fmt(limit * 0.8, 2)} turn/s 以下，或提高速度上限）`,
        )
      }
      await ensureClosedLoop()
      await write([{ path: 'axis0.controller.input_vel', value }], '速度目标')
      notify({ title: '已发送速度目标', message: `${value} turn/s`, tone: 'ok' })
    } catch (err) {
      notify({ title: '速度控制失败', message: err?.message || String(err), tone: 'error' })
    } finally {
      setBusy(false)
    }
  }

  const startTorque = async () => {
    setBusy(true)
    try {
      const value = Number(torqueTarget)
      if (!Number.isFinite(value)) throw new Error('目标转矩不是有效数字')
      if (Math.abs(value) > maxTorque * 1.01) {
        throw new Error(`目标转矩超过电流限制对应的 ${fmt(maxTorque, 4)} N·m`)
      }
      await ensureClosedLoop()
      await write([{ path: 'axis0.controller.input_torque', value }], '转矩目标')
      notify({ title: '已发送转矩目标', message: `${value} N·m`, tone: 'ok' })
    } catch (err) {
      notify({ title: '转矩控制失败', message: err?.message || String(err), tone: 'error' })
    } finally {
      setBusy(false)
    }
  }

  const stop = async () => {
    setBusy(true)
    try {
      await write([{ path: 'axis0.requested_state', value: 1 }], '停止电机')
      notify({ title: '电机已停止', message: '轴已切到空闲。', tone: 'warn' })
    } catch (err) {
      notify({ title: '停止失败', message: err?.message || String(err), tone: 'error' })
    } finally {
      setBusy(false)
    }
  }

  const encoderCalibration = async () => {
    setBusy(true)
    try {
      await write([{ path: 'axis0.requested_state', value: 7 }], '编码器偏置校准')
      notify({
        title: '编码器校准已启动',
        message: '电机会缓慢正反转动，完成后 is_ready 应为 true。',
        tone: 'warn',
      })
    } catch (err) {
      notify({ title: '校准启动失败', message: err?.message || String(err), tone: 'error' })
    } finally {
      setBusy(false)
      setConfirmType(null)
    }
  }

  const safeMotorCalibration = async () => {
    setBusy(true)
    try {
      const writes = [
        ...SAFE_MOTOR_CALIBRATION,
        { path: 'axis0.requested_state', value: 4 },
      ]
      const results = await write(writes, '安全参数 + 电机校准')
      const failed = results.find((item) => item.status !== 'ok')
      if (failed) throw new Error(`${failed.path}: ${failed.error}`)
      notify({
        title: '电机校准已启动',
        message: '参数已临时改为 3A / 1A / 0.5V。完成后请恢复确认基线。',
        tone: 'warn',
      })
    } catch (err) {
      notify({ title: '电机校准启动失败', message: err?.message || String(err), tone: 'error' })
    } finally {
      setBusy(false)
      setConfirmType(null)
    }
  }

  const applySafePreset = async () => {
    setBusy(true)
    try {
      const results = await write(SAFE_MOTOR_CALIBRATION, '安全校准参数')
      const failed = results.find((item) => item.status !== 'ok')
      if (failed) throw new Error(`${failed.path}: ${failed.error}`)
      notify({
        title: '安全校准参数已写入',
        message: '现在可以手动运行电机校准；完成后恢复确认基线。',
        tone: 'warn',
      })
    } catch (err) {
      notify({ title: '写入失败', message: err?.message || String(err), tone: 'error' })
    } finally {
      setBusy(false)
    }
  }

  const restoreBaseline = async () => {
    if (live.state !== 1) {
      notify({ title: '轴不在空闲状态', message: '先停止电机，再恢复确认基线。', tone: 'warn' })
      return
    }
    setBusy(true)
    try {
      const results = await write(CONFIRMED_BASELINE, '恢复确认基线')
      const failed = results.find((item) => item.status !== 'ok')
      if (failed) throw new Error(`${failed.path}: ${failed.error}`)
      notify({
        title: '确认基线已恢复',
        message: '运行参数与实测 R/L 已写回。需要保存到 Flash 才能掉电保留。',
        tone: 'ok',
      })
      await refresh()
    } catch (err) {
      notify({ title: '恢复失败', message: err?.message || String(err), tone: 'error' })
    } finally {
      setBusy(false)
    }
  }

  const tabInfo = TABS.find((item) => item.id === tab)

  return (
    <div className="page-stack">
      <section className="ops-hero compact-hero">
        <div className="ops-main">
          <div className="eyebrow">轴 0 · 控制</div>
          <div className="ops-state-line">
            <span className={`state-badge state-${stateInfo.tone}`}>{stateInfo.label}</span>
            <Badge tone={running ? 'ok' : 'neutral'}>{running ? '闭环使能' : '未使能'}</Badge>
          </div>
          <div className="ops-meta">
            <span>位置 <strong className="mono">{fmt(live.pos, 4)} turn</strong></span>
            <span>速度 <strong className="mono">{fmt(live.vel, 3)} turn/s</strong></span>
            <span>Iq <strong className="mono">{fmt(live.iq, 3)} A</strong></span>
            <span>编码器 <strong>{live.encoderReady ? '就绪' : '未就绪'}</strong></span>
          </div>
        </div>
        <div className="ops-actions">
          <Button variant="danger" icon={Square} onClick={stop} disabled={busy || live.state === 1}>
            停止电机
          </Button>
          <Button variant="secondary" icon={RefreshCw} onClick={refresh} disabled={status !== 'online'}>
            读取当前参数
          </Button>
        </div>
      </section>

      <div className="mode-tabs" role="tablist" aria-label="控制模式">
        {TABS.map((item) => (
          <button
            key={item.id}
            type="button"
            role="tab"
            aria-selected={tab === item.id}
            className={`mode-tab ${tab === item.id ? 'is-active' : ''}`.trim()}
            onClick={() => setTab(item.id)}
          >
            {item.label}
            <span className="mode-tab-sub">
              mode {item.mode} / input {item.inputMode}
            </span>
          </button>
        ))}
      </div>

      <div className="split-2 control-grid">
        <Card title="1. 控制参数" subtitle="修改后先应用，再执行运动。">
          <div className="form-grid">
            <SimpleField
              label="位置增益"
              value={params.pos_gain}
              unit="1/s"
              step="10"
              onChange={(value) => setParams((prev) => ({ ...prev, pos_gain: value }))}
            />
            <SimpleField
              label="速度增益"
              value={params.vel_gain}
              unit="A/(turn/s)"
              step="0.001"
              onChange={(value) => setParams((prev) => ({ ...prev, vel_gain: value }))}
            />
            <SimpleField
              label="速度积分增益"
              value={params.vel_integrator_gain}
              unit="A/(turn/s·s)"
              step="0.0005"
              onChange={(value) => setParams((prev) => ({ ...prev, vel_integrator_gain: value }))}
            />
            <SimpleField
              label="控制器速度上限"
              value={params.vel_limit}
              unit="turn/s"
              step="0.5"
              onChange={(value) => setParams((prev) => ({ ...prev, vel_limit: value }))}
              hint="安全上限，不是运动目标"
            />
            <SimpleField
              label="运行电流限制"
              value={params.current_lim}
              unit="A"
              step="0.1"
              onChange={(value) => setParams((prev) => ({ ...prev, current_lim: value }))}
              hint="确认基线 1.0A（空载）"
            />
            <SimpleField
              label="转矩常数"
              value={params.torque_constant}
              unit="N·m/A"
              step="0.0001"
              onChange={(value) => setParams((prev) => ({ ...prev, torque_constant: value }))}
              hint="按 KV980 估算 0.008439"
            />
          </div>
          <div className="form-grid form-grid-3">
            <SimpleField
              label="轨迹速度"
              value={params.traj_vel}
              unit="turn/s"
              step="0.1"
              onChange={(value) => setParams((prev) => ({ ...prev, traj_vel: value }))}
            />
            <SimpleField
              label="轨迹加速度"
              value={params.traj_accel}
              unit="turn/s²"
              step="0.1"
              onChange={(value) => setParams((prev) => ({ ...prev, traj_accel: value }))}
            />
            <SimpleField
              label="轨迹减速度"
              value={params.traj_decel}
              unit="turn/s²"
              step="0.1"
              onChange={(value) => setParams((prev) => ({ ...prev, traj_decel: value }))}
            />
          </div>
          <div className="card-foot-row">
            <span className="muted">
              将写入 control_mode={tabInfo.mode} / input_mode={tabInfo.inputMode}
            </span>
            <Button variant="primary" icon={Gauge} onClick={applyOnly} disabled={busy || status !== 'online'}>
              应用控制参数
            </Button>
          </div>
        </Card>

        <Card title="2. 目标与运动" subtitle="首次使能会先把输入清零，再发送目标，避免跳变。">
          {tab === 'position' && (
            <div className="stack">
              <label className="field">
                <span className="field-label">目标位置（绝对，turn）</span>
                <span className="input-wrap input-with-action">
                  <input
                    className="input"
                    type="number"
                    step="0.01"
                    value={target}
                    onChange={(event) => setTarget(event.target.value)}
                  />
                  <button
                    type="button"
                    className="input-action"
                    onClick={() => setTarget(String(live.pos ?? 0))}
                  >
                    用当前位置
                  </button>
                </span>
                <span className="field-hint">
                  当前 {fmt(live.pos, 4)} turn。1.0 = 电机一圈。
                </span>
              </label>
              <div className="button-row">
                <Button variant="primary" icon={Crosshair} onClick={moveTo} disabled={busy}>
                  移动到目标
                </Button>
                <Button
                  variant="secondary"
                  icon={MoveHorizontal}
                  onClick={() => moveRelative(-(Number(step) || 0))}
                  disabled={busy || !live.encoderReady}
                >
                  −{step} turn
                </Button>
                <Button
                  variant="secondary"
                  icon={MoveHorizontal}
                  onClick={() => moveRelative(Number(step) || 0)}
                  disabled={busy || !live.encoderReady}
                >
                  +{step} turn
                </Button>
              </div>
              <SimpleField
                label="相对步长"
                value={step}
                unit="turn"
                step="0.01"
                onChange={setStep}
                hint="0.1 turn 是常用低速测试步长"
              />
            </div>
          )}

          {tab === 'velocity' && (
            <div className="stack">
              <SimpleField
                label="目标速度（turn/s）"
                value={velocityTarget}
                unit="turn/s"
                step="0.05"
                onChange={setVelocityTarget}
                hint={`控制器上限 ${fmt(params.vel_limit, 2)} turn/s`}
              />
              <div className="button-row">
                <Button variant="primary" icon={Play} onClick={startVelocity} disabled={busy}>
                  开始速度控制
                </Button>
                <Button variant="secondary" icon={Square} onClick={stop} disabled={busy || !running}>
                  停转
                </Button>
              </div>
              <div className="callout callout-info">
                <ArrowLeftRight size={16} />
                <span>速度模式使用直通输入，没有梯形轨迹。停止时直接写 input_vel=0 或切空闲。</span>
              </div>
              <div className="callout callout-warn">
                <AlertTriangle size={16} />
                <span>
                  当前速度增益按位置模式整定（vel_gain 0.005 / 积分 0.001）。
                  速度模式直接跑高速容易积分饱和并 OVERSPEED；目标应 ≤ 速度上限的 80%，
                  更推荐用位置模式 + 梯形轨迹。
                </span>
              </div>
            </div>
          )}

          {tab === 'torque' && (
            <div className="stack">
              <SimpleField
                label="目标转矩（N·m）"
                value={torqueTarget}
                unit="N·m"
                step="0.0005"
                onChange={setTorqueTarget}
                hint={`当前电流限制对应最大 ${fmt(maxTorque, 4)} N·m`}
              />
              <div className="button-row">
                <Button variant="primary" icon={Zap} onClick={startTorque} disabled={busy}>
                  开始转矩控制
                </Button>
                <Button variant="secondary" icon={Square} onClick={stop} disabled={busy || !running}>
                  卸载
                </Button>
              </div>
              <div className="callout callout-warn">
                <AlertTriangle size={16} />
                <span>
                  转矩模式没有位置/速度保护。X2212 的 Kt≈0.0084 N·m/A，1A 仅对应约 8.4 mN·m。
                </span>
              </div>
            </div>
          )}

          <div className="motion-status">
            <div>
              <span>轴状态</span>
              <strong>{stateInfo.label}</strong>
            </div>
            <div>
              <span>编码器</span>
              <strong className={live.encoderReady ? 'text-ok' : 'text-danger'}>
                {live.encoderReady ? '就绪' : '未就绪'}
              </strong>
            </div>
            <div>
              <span>电机校准</span>
              <strong className={inductionInvalid ? 'text-danger' : 'text-ok'}>
                {inductionInvalid ? '电感无效' : '有效'}
              </strong>
            </div>
          </div>
        </Card>
      </div>

      <Card
        title="校准与维护"
        subtitle="校准会让电机转动。确认基线不需要重新做电机校准。"
        actions={<Badge tone={inductionInvalid ? 'danger' : 'ok'}>{inductionInvalid ? '校准值异常' : '校准值有效'}</Badge>}
      >
        <div className="maintenance-grid">
          <div className="maintenance-item">
            <div className="maintenance-icon"><RotateCcw size={20} /></div>
            <div>
              <strong>编码器偏置校准</strong>
              <p>每次上电后执行一次。没有 Z 相索引，无法跳过。</p>
            </div>
            <Button
              variant="secondary"
              onClick={() => setConfirmType('encoder')}
              disabled={busy || live.state !== 1}
            >
              开始校准
            </Button>
          </div>
          <div className="maintenance-item">
            <div className="maintenance-icon"><Wrench size={20} /></div>
            <div>
              <strong>重新电机校准（安全参数）</strong>
              <p>
                先写入 3A / 1A / 0.5V，再启动校准。当前 R={fmt(live.phaseResistance, 4)}Ω，
                L={fmt(live.phaseInductance, 6)}H。
              </p>
            </div>
            <Button
              variant="warning"
              onClick={() => setConfirmType('motor')}
              disabled={busy || live.state !== 1}
            >
              启动校准
            </Button>
          </div>
          <div className="maintenance-item">
            <div className="maintenance-icon"><ShieldAlert size={20} /></div>
            <div>
              <strong>恢复确认基线</strong>
              <p>写回 §9.2 运行参数和实测 R/L，不重新校准电机。</p>
            </div>
            <Button variant="primary" onClick={restoreBaseline} disabled={busy || live.state !== 1}>
              恢复
            </Button>
          </div>
        </div>

        <details className="details-block">
          <summary>为什么不再建议直接做“完整校准”？</summary>
          <div className="details-body">
            <p>
              X2212 的相电感只有约 15µH。原来的 2.0V 电感测试电压在 current_lim + margin
              下会迅速触发 <code>CURRENT_LIMIT_VIOLATION</code>，随后把 phase_inductance
              写成 <code>Infinity</code>，再进闭环就会立即报错。
            </p>
            <p>
              如果必须重测，先应用安全参数，再只做电机校准；成功后回到参数配置页恢复确认基线并保存。
            </p>
            <Button size="sm" variant="secondary" icon={RefreshCw} onClick={applySafePreset} disabled={busy}>
              仅写入安全校准参数
            </Button>
            <Button size="sm" variant="ghost" onClick={() => onNavigate('config')}>
              前往参数配置
            </Button>
          </div>
        </details>

        <div className="callout callout-warn">
          <ShieldAlert size={16} />
          <span>
            电流限制 1.0A 仅适用于空载/轻载。带载前先提高电源限流，再逐步提高 current_lim，并观察 FET 温度。
          </span>
        </div>
      </Card>

      <ConfirmDialog
        open={confirmType === 'encoder'}
        title="启动编码器偏置校准？"
        description="电机会缓慢正反转动。请确认电机已固定、轴可自由转动、周围没有异物。"
        confirmLabel="开始校准"
        tone="warn"
        requireCheck
        checkLabel="电机已固定，轴可自由转动"
        busy={busy}
        onCancel={() => setConfirmType(null)}
        onConfirm={encoderCalibration}
      />

      <ConfirmDialog
        open={confirmType === 'motor'}
        title="重新做电机校准？"
        description="会临时把运行参数改为 current_lim=3A、calibration_current=1A、校准电压=0.5V，然后启动电机校准。"
        confirmLabel="写入安全参数并校准"
        tone="warning"
        requireCheck
        checkLabel="我知道校准会让电机转动，且完成后必须恢复确认基线"
        busy={busy}
        onCancel={() => setConfirmType(null)}
        onConfirm={safeMotorCalibration}
      >
        <div className="callout callout-danger">
          <AlertTriangle size={16} />
          <span>
            如果电源只有 0.8A 限流，请先提高到 2A。校准失败会把 phase_inductance 留成无效值。
          </span>
        </div>
      </ConfirmDialog>
    </div>
  )
}
