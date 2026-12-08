import { useMemo, useState } from 'react'
import {
  AlertTriangle,
  CheckCircle2,
  CircleDot,
  Eraser,
  Play,
  RotateCcw,
  ShieldCheck,
  Square,
  Zap,
} from 'lucide-react'
import { useDevice } from '../hooks/useDevice'
import { Button, Card, ConfirmDialog, Stat, useToast } from '../components/ui'
import TrendChart from '../components/TrendChart'
import { LIVE } from '../utils/paths'
import { fmt, pct, toNumber, valueOf } from '../utils/format'
import { decodeErrors, describeAxisState, formatErrorValue } from '../utils/errors'

function useLive() {
  const { telemetry } = useDevice()
  return useMemo(() => {
    const get = (path) => toNumber(valueOf(telemetry, path))
    return {
      vbus: get(LIVE.vbus),
      ibus: get(LIVE.ibus),
      state: get(LIVE.state),
      iq: get(LIVE.iq),
      id: get(LIVE.id),
      iqSetpoint: get(LIVE.iqSetpoint),
      fetTemp: get(LIVE.fetTemp),
      motorTemp: get(LIVE.motorTemp),
      currentLim: get(LIVE.currentLim),
      phaseResistance: get(LIVE.phaseResistance),
      phaseInductance: get(LIVE.phaseInductance),
      pos: get(LIVE.pos),
      vel: get(LIVE.vel),
      shadowCount: get(LIVE.shadowCount),
      encoderReady: Boolean(toNumber(valueOf(telemetry, LIVE.encoderReady))),
      motorCalibrated: Boolean(toNumber(valueOf(telemetry, LIVE.motorCalibrated))),
      controlMode: get(LIVE.controlMode),
      overvoltage: get(LIVE.overvoltage),
      undervoltage: get(LIVE.undervoltage),
      maxRegen: get(LIVE.maxRegen),
    }
  }, [telemetry])
}

const CONTROL_MODE_LABEL = {
  0: '电压控制',
  1: '转矩控制',
  2: '速度控制',
  3: '位置控制',
}

export default function DashboardPage({ onNavigate }) {
  const { telemetry, history, write, command, status } = useDevice()
  const notify = useToast()
  const live = useLive()
  const [confirmOpen, setConfirmOpen] = useState(false)
  const [busy, setBusy] = useState(false)

  const stateInfo = describeAxisState(live.state)
  const errors = useMemo(() => decodeErrors(telemetry), [telemetry])
  const running = live.state === 8
  const calibrating = [3, 4, 7, 9, 10, 12, 13, 14].includes(live.state)
  const currentPct = live.currentLim > 0 ? pct(Math.abs(live.iq ?? 0), 0, live.currentLim) : 0
  const vbusPct = pct(live.vbus ?? 0, 8, 18)
  const fetPct = pct(live.fetTemp ?? 0, 20, 70)
  const motorInvalid =
    !live.motorCalibrated ||
    live.phaseResistance === null ||
    live.phaseInductance === null ||
    !Number.isFinite(live.phaseInductance) ||
    live.phaseInductance <= 0
  const canCloseLoop = live.encoderReady && !motorInvalid && !running
  const rpm = live.vel === null ? null : live.vel * 60

  const writeState = async (value, label, extraWrites = []) => {
    setBusy(true)
    try {
      const results = await write(
        [...extraWrites, { path: 'axis0.requested_state', value }],
        label,
      )
      const failed = results.find((item) => item.status !== 'ok')
      if (failed) throw new Error(failed.error || '写入失败')
      if (value === 8) {
        notify({ title: '已进入闭环', message: '位置/速度目标由运动控制页设置。', tone: 'ok' })
      } else if (value === 1) {
        notify({ title: '轴已停止', message: '电机已断使能。', tone: 'warn' })
      } else if (value === 7) {
        notify({
          title: '编码器偏置校准已启动',
          message: '电机会缓慢正反转动，请勿触碰。',
          tone: 'warn',
        })
      }
    } catch (err) {
      notify({ title: `${label}失败`, message: err?.message || String(err), tone: 'error' })
    } finally {
      setBusy(false)
      setConfirmOpen(false)
    }
  }

  const startClosedLoop = () => {
    if (!live.encoderReady) {
      notify({
        title: '编码器未就绪',
        message: '先做编码器偏置校准；当前没有 Z 相索引，重启后 is_ready 会变回 false。',
        tone: 'warn',
      })
      return
    }
    if (motorInvalid) {
      notify({
        title: '电机校准值无效',
        message: 'phase_inductance 不是有效数值。先到参数配置页恢复确认基线。',
        tone: 'error',
      })
      return
    }
    if (live.pos === null) {
      notify({ title: '位置未知', message: '等待编码器位置读数后再使能。', tone: 'warn' })
      return
    }
    // Always sync / zero the active setpoints before enabling. A stale
    // input_pos or input_vel from an earlier test would otherwise command an
    // immediate jump or a high-speed spin as soon as the axis arms.
    writeState(8, '进入闭环', [
      { path: 'axis0.controller.input_pos', value: live.pos },
      { path: 'axis0.controller.input_vel', value: 0 },
      { path: 'axis0.controller.input_torque', value: 0 },
    ])
  }

  const clearErrors = async () => {
    setBusy(true)
    try {
      await command('clear_errors', [])
      notify({
        title: '错误已清除',
        message: '如果故障根源仍在，下一次使能会再次触发同一错误。',
        tone: 'ok',
      })
    } catch (err) {
      notify({ title: '清除失败', message: err?.message || String(err), tone: 'error' })
    } finally {
      setBusy(false)
    }
  }

  const stepClass = (ok) => (ok ? 'step-done' : 'step-pending')

  return (
    <div className="page-stack">
      <section className={`ops-hero ${running ? 'is-running' : ''}`}>
        <div className="ops-main">
          <div className="eyebrow">轴 0 · 运行状态</div>
          <div className="ops-state-line">
            <span className={`state-badge state-${stateInfo.tone}`}>{stateInfo.label}</span>
            {calibrating && <span className="live-tag"><span className="pulse" />校准进行中</span>}
            {running && <span className="live-tag"><span className="pulse" />闭环使能</span>}
          </div>
          <p className="ops-description">{stateInfo.text}</p>
          <div className="ops-meta">
            <span>控制模式 <strong>{CONTROL_MODE_LABEL[live.controlMode] || '—'}</strong></span>
            <span>编码器 <strong>{live.encoderReady ? '已就绪' : '未就绪'}</strong></span>
            <span>电机校准 <strong>{live.motorCalibrated && !motorInvalid ? '有效' : '无效'}</strong></span>
            <span>位置 <strong className="mono">{fmt(live.pos, 4)} turn</strong></span>
          </div>
        </div>

        <div className="ops-actions">
          <Button
            variant="primary"
            icon={Play}
            onClick={startClosedLoop}
            disabled={!canCloseLoop || busy || status !== 'online'}
            title={!live.encoderReady ? '先做编码器偏置校准' : ''}
          >
            进入闭环
          </Button>
          <Button
            variant="secondary"
            icon={RotateCcw}
            onClick={() => setConfirmOpen(true)}
            disabled={busy || status !== 'online' || live.state !== 1}
          >
            编码器偏置校准
          </Button>
          <Button
            variant="ghost"
            icon={Square}
            onClick={() => writeState(1, '停止')}
            disabled={busy || status !== 'online' || live.state === 1}
          >
            停止
          </Button>
        </div>
      </section>

      <div className="stat-grid stat-grid-4">
        <Stat
          label="母线电压"
          value={fmt(live.vbus, 2)}
          unit="V"
          tone={live.vbus !== null && live.vbus < (live.undervoltage ?? 9) ? 'danger' : 'ok'}
          progress={vbusPct}
          hint={`保护范围 ${fmt(live.undervoltage, 1)}–${fmt(live.overvoltage, 1)} V`}
        />
        <Stat
          label="相电流 Iq"
          value={fmt(live.iq, 3)}
          unit="A"
          tone={currentPct > 90 ? 'danger' : currentPct > 65 ? 'warn' : 'info'}
          progress={currentPct}
          hint={`限制 ${fmt(live.currentLim, 2)} A · 设定 ${fmt(live.iqSetpoint, 3)} A`}
        />
        <Stat
          label="轴位置"
          value={fmt(live.pos, 4)}
          unit="turn"
          progress={((((live.pos ?? 0) % 1) + 1) % 1) * 100}
          hint={`计数 ${live.shadowCount === null ? '—' : Math.round(live.shadowCount)}`}
        />
        <Stat
          label="轴速度"
          value={fmt(live.vel, 3)}
          unit="turn/s"
          hint={`${fmt(rpm, 0)} rpm`}
        />
      </div>

      <div className="stat-grid stat-grid-4 compact">
        <Stat
          label="FET 温度"
          value={fmt(live.fetTemp, 1)}
          unit="°C"
          tone={live.fetTemp >= 60 ? 'danger' : live.fetTemp >= 45 ? 'warn' : 'ok'}
          progress={fetPct}
        />
        <Stat label="电机温度" value={live.motorTemp > 0 ? fmt(live.motorTemp, 1) : '—'} unit="°C" hint="未接热敏电阻时显示 —" />
        <Stat label="母线电流" value={fmt(live.ibus, 2)} unit="A" hint={`回馈限流 ${fmt(live.maxRegen, 2)} A`} />
        <Stat
          label="当前电流限制"
          value={fmt(live.currentLim, 2)}
          unit="A"
          hint="确认基线为空载 1.0A"
        />
      </div>

      <div className="split-2">
        <Card
          title="错误与保护"
          subtitle="按子系统解码错误位，并给出优先排查方向。"
          actions={
            <>
              {errors.total > 0 && (
                <Button
                  size="sm"
                  variant="secondary"
                  icon={Eraser}
                  onClick={clearErrors}
                  disabled={busy || status !== 'online'}
                >
                  清除错误
                </Button>
              )}
              {errors.total === 0 ? (
                <span className="badge badge-ok">无错误</span>
              ) : (
                <span className="badge badge-danger">{errors.total} 项错误</span>
              )}
            </>
          }
        >
          {errors.total === 0 ? (
            <div className="no-error">
              <CheckCircle2 size={26} />
              <div>
                <strong>所有子系统错误位为 0</strong>
                <p>
                  axis {formatErrorValue(telemetry, LIVE.axisError)} · motor{' '}
                  {formatErrorValue(telemetry, LIVE.motorError)} · encoder{' '}
                  {formatErrorValue(telemetry, LIVE.encoderError)} · controller{' '}
                  {formatErrorValue(telemetry, LIVE.controllerError)}
                </p>
              </div>
            </div>
          ) : (
            <div className="error-list">
              {errors.list.map((error, index) => (
                <div className="error-row" key={`${error.system}-${error.name}-${index}`}>
                  <div className="error-icon">
                    <AlertTriangle size={18} />
                  </div>
                  <div className="error-body">
                    <div className="error-title">
                      <span className="error-system">{error.system}</span>
                      <span className="error-name">{error.label}</span>
                      <code>{error.name}</code>
                    </div>
                    <p>{error.hint}</p>
                  </div>
                </div>
              ))}
            </div>
          )}
          <div className="error-raw">
            {errors.summary.map((group) => (
              <span key={group.key}>
                {group.title}: <code>{group.raw === null ? '—' : group.raw}</code>
              </span>
            ))}
          </div>
          {errors.total > 1 && (
            <p className="error-note">
              多个错误同时出现时，先处理控制器 OVERSPEED、电流限制、欠压等根因；
              电机侧的 UNKNOWN_* 和轴级 MOTOR_FAILED 往往是断使能后的级联位。
            </p>
          )}
        </Card>

        <Card title="开机自检" subtitle="达成全部条件后再进入闭环。">
          <ol className="pipeline">
            <li className={stepClass(Boolean(live.vbus))}>
              <CircleDot size={16} />
              <div>
                <strong>设备已连接</strong>
                <span>母线 {fmt(live.vbus, 2)} V</span>
              </div>
            </li>
            <li className={stepClass(!motorInvalid)}>
              <CircleDot size={16} />
              <div>
                <strong>电机校准值有效</strong>
                <span>
                  R {fmt(live.phaseResistance, 4)} Ω · L {fmt(live.phaseInductance, 6)} H
                </span>
              </div>
            </li>
            <li className={stepClass(live.encoderReady)}>
              <CircleDot size={16} />
              <div>
                <strong>编码器偏置就绪</strong>
                <span>{live.encoderReady ? 'is_ready = true' : '每次上电需手动校准'}</span>
              </div>
            </li>
            <li className={stepClass(live.state === 1 || running)}>
              <CircleDot size={16} />
              <div>
                <strong>轴状态允许运行</strong>
                <span>{stateInfo.label}</span>
              </div>
            </li>
          </ol>
          <div className="pipeline-action">
            <Button
              variant="secondary"
              size="sm"
              icon={ShieldCheck}
              onClick={() => onNavigate('config')}
            >
              打开参数配置 / 恢复基线
            </Button>
          </div>
        </Card>
      </div>

      <Card
        title="实时趋势"
        subtitle={`最近 ${Math.max(1, Math.round((history.t.length || 0) / 4))} 秒`}
        actions={<span className="badge badge-info">4 Hz</span>}
      >
        <div className="chart-grid">
          <TrendChart
            title="母线电压"
            unit="V"
            color="#1f6f9c"
            data={history.vbus}
            digits={2}
            height={132}
          />
          <TrendChart
            title="相电流 Iq"
            unit="A"
            color="#d96c0d"
            data={history.iq}
            digits={3}
            height={132}
            footer="正负号表示转矩方向"
          />
          <TrendChart
            title="轴速度"
            unit="turn/s"
            color="#177a52"
            data={history.vel}
            digits={3}
            height={132}
          />
        </div>
      </Card>

      <div className="callout callout-info safety-note">
        <ShieldCheck size={16} />
        <span>
          X2212 额定 2–4S，绝不能接 56V。空载确认电流 1.0A；提高电流前先提高电源限流并确认散热。
        </span>
      </div>

      <ConfirmDialog
        open={confirmOpen}
        title="启动编码器偏置校准？"
        description="电机会缓慢正反转动以对齐电角度。请确认电机已固定、轴可自由转动、周围没有异物。"
        confirmLabel="开始校准"
        tone="warn"
        requireCheck
        checkLabel="电机已固定，轴可自由转动"
        busy={busy}
        onCancel={() => setConfirmOpen(false)}
        onConfirm={() => writeState(7, '编码器偏置校准')}
      >
        <div className="callout callout-warn">
          <Zap size={16} />
          <span>校准期间不要触碰转子或编码器排线。完成后 is_ready 应为 true。</span>
        </div>
      </ConfirmDialog>
    </div>
  )
}
