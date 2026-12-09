import { useCallback, useEffect, useMemo, useState } from 'react'
import { ArrowLeftRight, ChevronRight, Crosshair, Download, Gauge, Play, Radio, RotateCw, Settings2, Square, Wrench } from 'lucide-react'
import { useDevice } from '../hooks/useDevice'
import { Badge, Button, Card, ConfirmDialog, useToast } from '../components/ui'
import { StopAxisButton } from '../components/AxisControls'
import BenchPlot from '../components/BenchPlot'
import MotorSection from '../components/MotorSection'
import { SAFE_MOTOR_CALIBRATION } from '../utils/defaults'
import { LIVE } from '../utils/paths'
import { fmt, toInputText, toNumber, valueOf } from '../utils/format'
import { MODE_LABELS } from '../utils/benchState'

const PARAMETERS = [
  ['位置增益', 'axis0.controller.config.pos_gain', '1/s'],
  ['速度增益', 'axis0.controller.config.vel_gain', 'N·m/(圈/秒)'],
  ['速度积分增益', 'axis0.controller.config.vel_integrator_gain', 'N·m/圈'],
  ['控制器速度上限', LIVE.velLimit, '圈/秒'],
  ['运行电流限制', LIVE.currentLim, 'A'],
  ['轨迹速度上限', 'axis0.trap_traj.config.vel_limit', '圈/秒'],
  ['轨迹加速度', 'axis0.trap_traj.config.accel_limit', '圈/秒²'],
  ['轨迹减速度', 'axis0.trap_traj.config.decel_limit', '圈/秒²'],
]
const PLOTS = [
  { title: '位置', unit: '圈', channels: [{ key: 'pos', label: '实测' }, { key: 'pos_setpoint', label: '轨迹', dashed: true }] },
  { title: '速度', unit: '圈/秒', channels: [{ key: 'vel', label: '实测' }, { key: 'vel_setpoint', label: '给定', dashed: true }] },
  { title: '位置误差', unit: '圈', minimumSpan: 0.003, channels: [{ key: 'tracking_error', label: '轨迹 − 实测' }] },
  { title: 'Iq', unit: 'A', minimumSpan: 0.1, channels: [{ key: 'iq', label: '实测' }, { key: 'iq_setpoint', label: '给定', dashed: true }] },
]
const EMPTY = []
const MODES = [
  { id: 3, icon: Crosshair, label: '位置', description: '梯形轨迹' },
  { id: 2, icon: Gauge, label: '速度', description: '圈/秒' },
  { id: 1, icon: RotateCw, label: '转矩', description: 'N·m' },
]

function numeric(raw, label, minimum = -Infinity, maximum = Infinity) {
  const value = toNumber(raw)
  if (!Number.isFinite(value) || value < minimum || value > maximum) {
    throw new Error(`${label}超出可用范围`)
  }
  return value
}

function Field({ label, unit, value, onChange, min, max, step = 'any', disabled }) {
  return (
    <label className="field">
      <span className="field-label">{label}</span>
      <span className="input-wrap">
        <input className="input" type="number" min={min} max={max} step={step} value={value}
          onChange={(event) => onChange(event.target.value)} disabled={disabled} />
        <span className="input-unit">{unit}</span>
      </span>
    </label>
  )
}

function Result({ run, serial }) {
  if (!run) return <Card title="本次结果"><p className="muted">完成一次往返或独立采集后，结果和下载会出现在这里。</p></Card>
  const { metrics } = run
  const labels = { running: '正在采集', completed: '采集完成', failed: '异常中止', cancelled: '已取消' }
  const scored = run.kind === 'test' && run.status === 'completed' && metrics?.stop_confirmed
  const usable = scored && metrics.rate_hz >= 200 && metrics.gap_count === 0
  const passed = usable && metrics.position_pp !== null && metrics.position_pp < 0.01
    && metrics.holds.length === 2 && metrics.holds.every((hold) => hold.iq_pp < 0.5)
    && !Object.values(metrics.errors).some(Boolean)
  const hold = (index) => fmt(metrics?.holds[index]?.iq_pp, 4)
  return (
    <Card title="本次结果" subtitle={run.kind === 'test' ? '0.1 圈往返' : '独立采集'}
      actions={metrics && run.samples > 0 && <a className="btn btn-secondary btn-sm"
        href={`/api/devices/${encodeURIComponent(serial)}/runs/${run.id}/archive`}>
        <Download size={16} /> 下载 CSV 与参数快照
      </a>}>
      <div className="bench-result-head">
        <Badge tone={run.status === 'failed' ? 'danger' : 'info'}>{labels[run.status]}</Badge>
        {scored && <Badge tone={passed ? 'ok' : 'warn'}>{!usable ? '采样质量不足' : passed ? '本次指标通过' : '本次指标未通过'}</Badge>}
        <span>{run.samples} 点 · {fmt(run.elapsed, 2)} s {run.phase && `· ${run.phase}`}</span>
      </div>
      {run.reason && <p className="bench-run-reason">{run.reason}</p>}
      {metrics && <>
        <dl className="bench-metrics">
          <div><dt>目标端保持 Iq 峰峰值</dt><dd>{hold(0)} A</dd></div>
          <div><dt>起点端保持 Iq 峰峰值</dt><dd>{hold(1)} A</dd></div>
          <div><dt>往返位置误差峰峰值</dt><dd>{fmt(metrics.position_pp, 5)} 圈</dd></div>
          <div><dt>实际采集速率</dt><dd>{fmt(metrics.rate_hz, 1)} Hz</dd></div>
          <div><dt>最长间隔 / 超 25 ms</dt><dd>{fmt(metrics.max_gap_ms, 2)} ms / {metrics.gap_count} 次</dd></div>
          <div><dt>最大 |Iq| / FET 峰值</dt><dd>{fmt(metrics.iq_peak, 3)} A / {fmt(metrics.fet_max, 1)} °C</dd></div>
        </dl>
        <p className="bench-error-codes">错误码（板卡 / 轴 / 电机 / 编码器 / 控制器）
          <code>{Object.keys(metrics.errors).length ? Object.values(metrics.errors).map((value) => `0x${value.toString(16)}`).join(' / ') : ' —'}</code>
        </p>
      </>}
    </Card>
  )
}

export default function ControlPage({ onNavigate }) {
  const { bench, status, telemetry, history, serial, devices, run, read, write, workbench } = useDevice()
  const notify = useToast()
  const [selectedMode, setSelectedMode] = useState(null)
  const [params, setParams] = useState({})
  const [applied, setApplied] = useState({})
  const [step, setStep] = useState('0.1')
  const [absolute, setAbsolute] = useState('')
  const [setpoint, setSetpoint] = useState('')
  const [duration, setDuration] = useState('10')
  const [dialog, setDialog] = useState(null)
  const [busy, setBusy] = useState(false)
  const [detail, setDetail] = useState(null)
  const [window, setWindow] = useState('overview')
  const [cursor, setCursor] = useState(null)
  const legacy = devices.find((device) => String(device.serial_number) === String(serial))?.fw_version_minor === 5
  const active = run?.status === 'running'
  const testing = active && run.kind === 'test'
  const mode = selectedMode ?? (MODE_LABELS[bench.mode] ? bench.mode : 3)
  const modeMatches = mode === bench.mode && bench.inputMode === (mode === 3 ? 5 : 1)
  const changed = PARAMETERS.some(([, path]) => params[path] !== applied[path])
  const canArm = legacy && bench.canArm && !testing && modeMatches && !changed && !busy
  const canMove = legacy && bench.canMove && !testing && modeMatches && !changed && !busy
  const pos = toNumber(valueOf(telemetry, LIVE.pos))
  const currentLimit = toNumber(valueOf(telemetry, LIVE.currentLim))
  const velLimit = toNumber(valueOf(telemetry, LIVE.velLimit))
  const torqueConstant = toNumber(valueOf(telemetry, LIVE.torqueConstant))
  const canCalibrate = legacy && bench.idle && bench.protectionReady && bench.powerReady && !active && !busy
  const canSwitch = legacy && bench.idle && !active && !busy
  const writeParameters = useCallback(async (writes, label) => {
    const results = await write(writes, label)
    const failed = results.find((item) => item.status !== 'ok')
    if (failed) throw new Error(`${failed.path} · ${failed.error}`)
  }, [write])

  const refresh = useCallback(async () => {
    const values = await read(PARAMETERS.map(([, path]) => path))
    const next = Object.fromEntries(PARAMETERS.map(([, path]) => [path, toInputText(valueOf(values, path))]))
    setParams(next)
    setApplied(next)
  }, [read])

  useEffect(() => {
    if (status === 'online') refresh().catch((err) => notify({ title: '读取参数失败', message: err.message, tone: 'error' }))
  }, [status, serial, refresh, notify])

  useEffect(() => {
    if (bench.online && selectedMode === bench.mode) setSelectedMode(null)
  }, [bench.online, bench.mode, selectedMode])

  const runId = run?.id
  const runStatus = run?.status
  useEffect(() => {
    if (!runId || status !== 'online' || window === 'live') return
    let disposed = false
    let pending = false
    const update = async () => {
      if (pending) return
      pending = true
      try {
        const selected = window === 'overview' ? (runStatus === 'running' ? 'latest' : null)
          : window === 'latest' ? 'latest' : Number(window)
        const result = await workbench('run_detail', { run_id: runId, window: selected })
        if (!disposed) setDetail(result)
      } catch {
        if (!disposed) setDetail(null)
      } finally {
        pending = false
      }
    }
    update()
    const timer = runStatus === 'running' ? setInterval(update, 550) : null
    return () => { disposed = true; clearInterval(timer) }
  }, [status, runId, runStatus, window, workbench])

  const act = async (title, fn) => {
    setBusy(true)
    try {
      await fn()
    } catch (err) {
      notify({ title, message: err.message, tone: 'error' })
    } finally {
      setBusy(false)
    }
  }

  const applyMode = () => act('模式切换未确认', async () => {
    await writeParameters([
      { path: LIVE.controlMode, value: mode },
      { path: LIVE.inputMode, value: mode === 3 ? 5 : 1 },
    ], '应用控制模式')
    notify({ title: `已读回${MODE_LABELS[mode]}`, tone: 'ok' })
  })
  const applyParameters = () => act('应用失败', async () => {
    const writes = PARAMETERS.filter(([, path]) => params[path] !== applied[path]).map(([label, path]) => ({
      path, value: numeric(params[path], label, path.includes('gain') ? 0 : 0.000001),
    }))
    if (!writes.length) return
    await writeParameters(writes, '应用控制参数')
    await refresh()
    notify({ title: '运行参数已读回', message: '需要掉电保留时，在参数配置页保存到 Flash。', tone: 'ok' })
  })
  const arm = () => act('闭环使能未确认', async () => {
    await workbench('arm', { mode })
    notify({ title: '设备已确认闭环', message: '已同步当前位置并清零速度、转矩输入。', tone: 'ok' })
  })
  const send = (value, options = {}) => act('目标未确认', async () => {
    const actual = await workbench('target', { mode, value, ...options })
    notify({ title: '目标已读回', message: fmt(actual, 5), tone: 'ok' })
  })
  const relative = (sign) => {
    try {
      send(sign * numeric(step, '相对步长', 0.000001, 1), { relative: true })
    } catch (err) {
      notify({ title: '步长无效', message: err.message, tone: 'warn' })
    }
  }
  const preview = () => act('暂不能运行往返', async () => {
    const plan = await workbench('test_preview')
    setDialog({ kind: 'test', ...plan })
    setWindow('overview')
  })
  const confirm = () => act('操作未确认', async () => {
    if (dialog.kind === 'test') {
      await workbench('test', { expected: dialog.config, origin: dialog.origin })
    } else if (dialog.kind === 'absolute') {
      await workbench('target', { mode: 3, value: dialog.destination, origin: dialog.origin })
      notify({ title: '绝对位置目标已读回', message: `${fmt(dialog.destination, 5)} 圈`, tone: 'ok' })
    } else {
      if (dialog.kind === 'motor') await writeParameters(SAFE_MOTOR_CALIBRATION, '应用低电流校准参数')
      await workbench('calibrate', { state: dialog.kind === 'motor' ? 4 : 7 })
      notify({ title: '校准已启动', message: '在顶栏观察轴状态，等待回到空闲。', tone: 'warn' })
    }
    setDialog(null)
  })
  const startRecord = () => act('采集未启动', async () => {
    setWindow('overview')
    await workbench('record', { duration: numeric(duration, '采集时长', 1, 305) })
  })
  const isLastRun = window !== 'live' && detail?.id === runId && Boolean(runId)
  const rows = useMemo(() => {
    const points = isLastRun ? detail.preview : history.t.slice(-80).map((stamp, i) => {
      const index = Math.max(0, history.t.length - 80) + i
      return {
        t: (stamp - history.t[Math.max(0, history.t.length - 80)]) / 1000,
        pos: history.pos[index], vel: history.vel[index], iq: history.iq[index],
        pos_setpoint: history.posSetpoint[index], vel_setpoint: history.velSetpoint[index],
        iq_setpoint: history.iqSetpoint[index],
      }
    })
    return points.map((point) => ({ ...point,
      iq: point.armed === false ? null : point.iq,
      iq_setpoint: point.armed === false ? null : point.iq_setpoint,
      tracking_error: Number.isFinite(point.pos_setpoint) && Number.isFinite(point.pos)
        ? point.pos_setpoint - point.pos : null,
    }))
  }, [isLastRun, detail, history])
  const events = isLastRun ? detail.events : EMPTY
  const absValue = toNumber(absolute)
  const absDelta = Number.isFinite(absValue) && Number.isFinite(pos) ? absValue - pos : null
  const stepValue = toNumber(step)
  const stepValid = Number.isFinite(stepValue) && stepValue >= 0.000001 && stepValue <= 1
  const targetValue = toNumber(setpoint)
  const targetLimit = mode === 2 && velLimit > 0 ? 0.8 * velLimit
    : mode === 1 && currentLimit > 0 && torqueConstant > 0 ? currentLimit * torqueConstant : null
  const targetValid = Number.isFinite(targetValue) && Number.isFinite(targetLimit) && Math.abs(targetValue) <= targetLimit
  const activeConfig = dialog?.config
  const testReady = legacy && bench.canArm && !active && !busy && mode === 3 && modeMatches && !changed
    && currentLimit > 0 && currentLimit <= 1.000002
  const motionMessage = bench.faulted && bench.online ? bench.reason : bench.calibrating ? bench.text
    : bench.running ? '已使能 · 可发送目标' : bench.reason || (changed ? '有未应用的整定参数' : '空闲 · 电机已断使能')

  return (
    <div className="page-stack bench-page">
      <div className="bench-layout">
        <MotorSection telemetry={telemetry} bench={bench} />
        <div className="bench-controls">
          <Card title="运动控制" className="bench-motion">
            <div className="bench-mode-group" role="group" aria-label="选择控制模式">
              {MODES.map(({ id, icon, label, description }) => {
                const Icon = icon
                return (
                  <button type="button" key={id} aria-pressed={mode === id}
                    onClick={() => { setSelectedMode(id); setSetpoint('') }}
                    disabled={!canSwitch} className={mode === id ? 'is-selected' : ''}>
                    <Icon size={22} aria-hidden="true" />
                    <strong>{label}</strong>
                    <small>{description}</small>
                    {bench.online && bench.mode === id && <span className="bench-mode-pin">
                      {bench.inputMode === (id === 3 ? 5 : 1) ? '当前' : '输入待同步'}
                    </span>}
                  </button>
                )
              })}
            </div>
            <div className="bench-mode-action">
              <p role="status">{bench.online && !modeMatches && canSwitch ? `${MODE_LABELS[mode]}待应用` : motionMessage}</p>
              {bench.online && (bench.armed === 1 || bench.calibrating)
                ? <StopAxisButton />
                : !modeMatches
                  ? <Button variant="primary" icon={ChevronRight} onClick={applyMode} disabled={!canSwitch}>应用{MODE_LABELS[mode]}</Button>
                  : <Button variant="primary" icon={Play} disabled={!canArm} onClick={arm}>进入闭环</Button>}
            </div>
            {bench.online && bench.faulted
              ? <Button variant="secondary" size="sm" onClick={() => onNavigate('dashboard')}>查看故障详情</Button>
              : canCalibrate && bench.motorReady && !bench.encoderReady
                ? <Button variant="secondary" size="sm" icon={Wrench} onClick={() => setDialog({ kind: 'encoder' })}>校准编码器偏置</Button>
                : null}
            <div className="bench-target">
              {mode === 3 ? <>
                <div className="bench-step">
                  <Field label="相对步长" unit="圈" value={step} onChange={setStep} min={0.000001} max={1} disabled={testing} />
                  <div className="bench-step-buttons">
                    <Button onClick={() => relative(-1)} disabled={!canMove || !stepValid}>−{fmt(stepValue, 4)} 圈</Button>
                    <Button onClick={() => relative(1)} disabled={!canMove || !stepValid}>+{fmt(stepValue, 4)} 圈</Button>
                  </div>
                </div>
                <details className="bench-details">
                  <summary>绝对位置</summary>
                  <Field label="目标位置" unit="圈" value={absolute} onChange={setAbsolute} />
                  <div className="bench-inline">
                    <span>相对当前位置 {absDelta > 0 ? '+' : ''}{fmt(absDelta, 4)} 圈</span>
                    <Button size="sm" disabled={!canMove || absDelta === null || Math.abs(absDelta) > 1}
                      onClick={() => setDialog({ kind: 'absolute', origin: pos, destination: absValue })}>预览目标</Button>
                  </div>
                </details>
              </> : <>
                <div className="bench-inline">
                  <Field label={mode === 2 ? '速度目标' : '转矩目标'} unit={mode === 2 ? '圈/秒' : 'N·m'}
                    value={setpoint} onChange={setSetpoint} />
                  <Button disabled={!canMove || !targetValid} onClick={() => send(targetValue)}>发送目标</Button>
                </div>
                <p className="field-hint">{mode === 2 ? '速度环待整定。' : '空载转矩可能使转子持续加速。'}
                  {Number.isFinite(targetLimit) && `目标范围 ±${fmt(targetLimit, 4)} ${mode === 2 ? '圈/秒' : 'N·m'}。`}</p>
              </>}
            </div>
          </Card>
          <Card title="测试与采集" className="bench-test">
            {!legacy && <p className="callout callout-warn">运动与测试流程适用于 0.5.x。</p>}
            <div className="bench-primary">
              <div><strong>0.1 圈往返</strong><p>前进 → 保持 2 秒 → 返回 → 保持 2 秒</p></div>
              <Button icon={ArrowLeftRight} onClick={preview} disabled={!testReady}>预览并运行</Button>
            </div>
            {(currentLimit > 1.000002 || (bench.online && (mode !== 3 || !modeMatches))) &&
              <p className="field-hint">自动往返需要位置控制、梯形轨迹和 ≤ 1 A 的运行限流。</p>}
            <div className="bench-inline bench-capture-action">
              <Field label="独立采集时长" unit="秒" value={duration} onChange={setDuration} min={1} max={305} disabled={active} />
              {active
                ? <Button icon={Square} disabled={busy} onClick={() => act('取消请求失败', () => workbench('run_cancel', { run_id: run.id }))}>取消{testing ? '测试' : '采集'}</Button>
                : <Button icon={Radio} onClick={startRecord} disabled={!legacy || !bench.online || busy}>开始采集</Button>}
            </div>
          </Card>
          <details className="bench-details bench-settings">
            <summary><Settings2 size={16} /> 整定参数 {changed && <Badge tone="warn">有未应用修改</Badge>}</summary>
            <div className="bench-param-grid">
              {PARAMETERS.map(([label, path, unit]) => (
                <Field key={path} label={label} unit={unit} value={params[path] ?? ''}
                  onChange={(value) => setParams((prev) => ({ ...prev, [path]: value }))} disabled={!bench.idle || active} />
              ))}
            </div>
            <div className="bench-inline">
              <Button size="sm" disabled={!bench.online || active || busy} onClick={() => act('读取失败', refresh)}>读回设备</Button>
              <Button size="sm" variant="primary" disabled={!canSwitch || !changed} onClick={applyParameters}>应用到运行参数</Button>
            </div>
          </details>
          <details className="bench-details bench-settings">
            <summary><Wrench size={16} /> 校准与维护</summary>
            <div className="bench-inline">
              <Button size="sm" disabled={!canCalibrate || !bench.motorReady}
                onClick={() => setDialog({ kind: 'encoder' })}>编码器偏置校准</Button>
              <Button size="sm" disabled={!canCalibrate}
                onClick={() => setDialog({ kind: 'motor' })}>重测电机 R/L</Button>
            </div>
            <Button size="sm" variant="ghost" onClick={() => onNavigate('config')}>打开参数配置与确认基线</Button>
          </details>
        </div>
        <Card className="bench-signals" title="给定与实测" subtitle={isLastRun
          ? (active ? '独立采集 · 最近 2 秒' : '本次记录 · 图表与事件共用时间轴')
          : runId && window !== 'live' && status === 'online' ? '正在读取采集波形'
            : bench.online ? '实时监看 · 约 4 Hz · 最近 80 点' : '实时遥测中断'}
          actions={runId && <select className="input bench-window" aria-label="曲线时间范围" value={window}
            onChange={(event) => { setWindow(event.target.value); setCursor(null) }}>
            <option value="overview">{active ? '最新波形' : '完整波形'}</option>
            {!active && <option value="latest">末尾 2 秒</option>}
            {run.metrics?.holds.map(({ direction }, index) => <option key={direction} value={index}>{index === 0 ? '目标端保持' : '起点端保持'}</option>)}
            <option value="live">实时监看</option>
          </select>}>
          <div className="bench-plots">
            {PLOTS.map((plot) => <BenchPlot key={plot.title} {...plot} rows={rows} events={events} cursor={cursor} setCursor={setCursor} />)}
          </div>
          {isLastRun && detail.preview_stride > 1 && <p className="field-hint">完整视图抽取显示，原始采样点见下载文件。</p>}
          {events.length > 0 && <div className="bench-events" aria-label="测试事件">
            {events.map((event, index) => <button type="button" key={index} onClick={() => setCursor(event.t)}>
              <time>{fmt(event.t, 2)} s</time> {event.label}
            </button>)}
          </div>}
        </Card>
      </div>
      <Result run={run} serial={serial} />

      <ConfirmDialog open={Boolean(dialog)}
        title={dialog?.kind === 'test' ? '确认 0.1 圈往返测试' : dialog?.kind === 'absolute' ? '确认绝对位置移动'
          : dialog?.kind === 'motor' ? '启动电机参数校准？' : '启动编码器偏置校准？'}
        description={dialog?.kind === 'test' ? '测试会使能轴 0，返回起点后自动请求断使能。'
          : dialog?.kind === 'absolute' ? '轴 0 将按当前轨迹参数移动。' : '校准会使电机转动。'}
        confirmLabel={dialog?.kind === 'test' ? '运行往返测试' : dialog?.kind === 'absolute' ? '发送绝对目标' : '启动校准'}
        tone={dialog?.kind === 'absolute' ? 'primary' : 'warning'} busy={busy} requireCheck
        checkLabel={dialog?.kind === 'absolute' ? '确认方向、位移和轴的活动范围' : '确认电机已固定、空载可自由转动、电源已限流且可手动断电'}
        onConfirm={confirm} onCancel={() => setDialog(null)}>
        {activeConfig && <dl className="bench-metrics">
          <div><dt>起点 → 目标 → 返回</dt><dd>{fmt(dialog.origin, 4)} → {fmt(dialog.origin + 0.1, 4)} → {fmt(dialog.origin, 4)} 圈</dd></div>
          <div><dt>运行电流限制</dt><dd>{fmt(activeConfig[LIVE.currentLim], 2)} A</dd></div>
          <div><dt>轨迹限速</dt><dd>{fmt(activeConfig['axis0.trap_traj.config.vel_limit'], 3)} 圈/秒</dd></div>
          <div><dt>加速 / 减速</dt><dd>{fmt(activeConfig['axis0.trap_traj.config.accel_limit'], 3)} / {fmt(activeConfig['axis0.trap_traj.config.decel_limit'], 3)} 圈/秒²</dd></div>
        </dl>}
        {dialog?.kind === 'absolute' && <p>{fmt(dialog.origin, 4)} → {fmt(dialog.destination, 4)} 圈 · 位移 {fmt(dialog.destination - dialog.origin, 4)} 圈</p>}
        {dialog?.kind === 'motor' && <p>先应用 3 A 运行限流、1 A 校准电流和 0.5 V 校准电压。完成后检查 R/L 并恢复确认基线。</p>}
      </ConfirmDialog>
    </div>
  )
}
