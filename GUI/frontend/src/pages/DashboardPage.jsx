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
import { decodeErrors, formatErrorValue } from '../utils/errors'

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
  const { telemetry, history, workbench, stopAxis, bench, run, faultRecord } = useDevice()
  const notify = useToast()
  const live = useLive()
  const [confirmOpen, setConfirmOpen] = useState(false)
  const [busy, setBusy] = useState(false)

  const stateInfo = bench
  const errors = useMemo(() => decodeErrors(telemetry), [telemetry])
  const running = bench.running
  const calibrating = [3, 4, 7, 9, 10, 12, 13, 14].includes(live.state)
  const currentPct = live.currentLim > 0 ? pct(Math.abs(live.iq ?? 0), 0, live.currentLim) : 0
  const vbusPct = pct(live.vbus ?? 0, 8, 18)
  const fetPct = pct(live.fetTemp ?? 0, 20, 70)
  const motorInvalid = !bench.motorReady
  const captureActive = run?.status === 'running'
  const canCloseLoop = bench.canArm && !(captureActive && run.kind === 'test')
  const rpm = live.vel === null ? null : live.vel * 60

  const action = async (label, operation) => {
    setBusy(true)
    try {
      const message = await operation()
      notify({ title: label, message, tone: 'ok' })
    } catch (err) {
      notify({ title: '操作未确认', message: err.message, tone: 'error' })
    } finally {
      setBusy(false)
      setConfirmOpen(false)
    }
  }
  const primaryErrors = errors.list.filter((item) => !item.secondary)
  const secondaryErrors = errors.list.filter((item) => item.secondary)
  const renderError = (error) => (
    <div className="error-row" key={`${error.system}-${error.name}`}>
      <div className="error-icon"><AlertTriangle size={18} /></div>
      <div className="error-body">
        <div className="error-title">
          <span className="error-system">{error.system}</span>
          <span className="error-name">{error.label}</span><code>{error.name}</code>
        </div>
        <p>{error.hint}</p>
      </div>
    </div>
  )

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
            <span>{bench.armed === 1 ? '已使能' : bench.online ? '未使能' : '使能未知'}</span>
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
            onClick={() => action('设备已确认闭环', async () => { await workbench('arm'); return '已同步当前位置并清零速度、转矩输入。' })}
            disabled={!canCloseLoop || busy}
            title={bench.reason}
          >
            进入闭环
          </Button>
          <Button
            variant="secondary"
            icon={RotateCcw}
            onClick={() => setConfirmOpen(true)}
            disabled={busy || !bench.idle || !bench.protectionReady || !bench.powerReady || !bench.motorReady || captureActive}
          >
            编码器偏置校准
          </Button>
          <Button
            variant="ghost"
            icon={Square}
            onClick={() => action('已确认停止输出', stopAxis)}
            disabled={busy || !bench.online || bench.idle}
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
          value={bench.armed === 1 ? fmt(live.iq, 3) : '—'}
          unit="A"
          tone={currentPct > 90 ? 'danger' : currentPct > 65 ? 'warn' : 'info'}
          progress={bench.armed === 1 ? currentPct : undefined}
          hint={bench.armed === 1 ? `限制 ${fmt(live.currentLim, 2)} A · 设定 ${fmt(live.iqSetpoint, 3)} A` : '断使能或未确认使能'}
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
                  onClick={() => action('清错已执行，现场已记录', async () => {
                    const result = await workbench('clear')
                    if (!result.cleared) throw new Error(result.error || '读回仍有锁存故障')
                    return '错误位已读回为 0。请检查后手动重新使能。'
                  })}
                  disabled={busy || !bench.idle || captureActive}
                >
                  清除错误
                </Button>
              )}
              {bench.protectionReady ? (
                <span className="badge badge-ok">无错误</span>
              ) : (
                <span className="badge badge-danger">{errors.total ? `${errors.total} 项错误` : '读数待确认'}</span>
              )}
            </>
          }
        >
          {bench.protectionReady ? (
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
              {primaryErrors.map(renderError)}
              {secondaryErrors.length > 0 && <details className="bench-details">
                <summary>{secondaryErrors.length} 个汇总位或伴随位</summary>
                {secondaryErrors.map(renderError)}
              </details>}
              {!errors.total && <p>等待完整错误码读回。</p>}
            </div>
          )}
          <div className="error-raw">
            {errors.summary.map((group) => (
              <span key={group.key}>
                {group.title}: <code>{group.raw === null ? '—' : group.raw}</code>
              </span>
            ))}
          </div>
          {faultRecord && <details className="bench-details">
            <summary>最近一次清错现场 · {new Date(faultRecord.time).toLocaleTimeString()}</summary>
            <pre className="bench-fault-record">{JSON.stringify(faultRecord.before, null, 2)}</pre>
          </details>}
        </Card>

        <Card title="开机自检" subtitle="达成全部条件后再进入闭环。">
          <ol className="pipeline">
            <li className={stepClass(bench.online && bench.powerReady)}>
              <CircleDot size={16} />
              <div>
                <strong>设备通信及母线电压</strong>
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
            <li className={stepClass(bench.protectionReady)}>
              <CircleDot size={16} />
              <div>
                <strong>保护状态</strong>
                <span>{bench.protectionReady ? '错误位为 0' : bench.reason}</span>
              </div>
            </li>
            <li className={stepClass(bench.idle || running)}>
              <CircleDot size={16} />
              <div><strong>轴状态</strong><span>{stateInfo.label}</span></div>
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
        actions={<span className="badge badge-info">约 4 Hz</span>}
      >
        <div className="chart-grid">
          <TrendChart
            title="母线电压"
            unit="V"
            color="#616161"
            data={history.vbus}
            digits={2}
            height={132}
          />
          <TrendChart
            title="相电流 Iq"
            unit="A"
            color="#7c7c7c"
            data={history.iq}
            digits={3}
            height={132}
            footer="正负号表示转矩方向"
          />
          <TrendChart
            title="轴速度"
            unit="turn/s"
            color="#626262"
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
        checkLabel="电机已固定，轴可自由转动，电源已限流"
        busy={busy}
        onCancel={() => setConfirmOpen(false)}
        onConfirm={() => action('编码器偏置校准已启动', async () => { await workbench('calibrate', { state: 7 }); return '等待轴回到空闲并检查编码器是否就绪。' })}
      >
        <div className="callout callout-warn">
          <Zap size={16} />
          <span>校准期间不要触碰转子或编码器排线。完成后 is_ready 应为 true。</span>
        </div>
      </ConfirmDialog>
    </div>
  )
}
