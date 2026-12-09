import { useCallback, useEffect, useMemo, useState } from 'react'
import {
  AlertTriangle,
  CheckCircle2,
  RefreshCw,
  RotateCcw,
  Save,
  Search,
  SlidersHorizontal,
  Terminal,
} from 'lucide-react'
import { useDevice } from '../hooks/useDevice'
import { Badge, Button, Card, ConfirmDialog, Toggle, useToast } from '../components/ui'
import {
  BASELINE_SUMMARY,
  CALIBRATION_FIELDS,
  CONFIG_FIELDS,
  CONFIG_SECTIONS,
  CONFIRMED_BASELINE,
} from '../utils/defaults'
import { LIVE } from '../utils/paths'
import { fmt, parseLooseValue, toInputText, toNumber, valueOf } from '../utils/format'
import { describeAxisState } from '../utils/errors'

function isError(raw) {
  return Boolean(raw && typeof raw === 'object' && 'error' in raw)
}

function rawToInput(field, raw) {
  if (raw === undefined || raw === null || isError(raw)) return ''
  if (field.kind === 'bool') return raw ? 'true' : 'false'
  return toInputText(raw)
}

function decodeInput(field, raw) {
  if (field.kind === 'bool') return raw === 'true' || raw === true
  if (field.kind === 'enum' || field.kind === 'int') {
    const value = Number.parseInt(raw, 10)
    if (!Number.isFinite(value)) throw new Error(`${field.label} 需要整数`)
    return value
  }
  const text = String(raw).trim()
  if (text === '') throw new Error(`${field.label} 不能为空`)
  if (text === '∞' || /^(-)?inf(inity)?$/i.test(text)) {
    throw new Error('JSON 接口不能写入 Infinity；请保持当前值或使用命令台')
  }
  const value = Number(text)
  if (!Number.isFinite(value)) throw new Error(`${field.label} 需要数字`)
  return value
}

function displayValue(field, raw) {
  if (raw === undefined) return '—'
  if (isError(raw)) return '读取失败'
  if (field.kind === 'bool') return raw ? '开启' : '关闭'
  if (field.kind === 'enum') {
    const option = field.options?.find((item) => Number(item.value) === Number(raw))
    return option ? option.label : String(raw)
  }
  if (raw === 'Infinity') return '∞'
  if (raw === '-Infinity') return '-∞'
  const text = fmt(raw, field.kind === 'int' ? 0 : 4)
  return field.unit ? `${text} ${field.unit}` : text
}

function sameValue(field, raw, current) {
  if (raw === undefined) return true
  if (isError(current) || current === undefined) return false
  if (field.kind === 'bool') return (raw === 'true') === Boolean(current)
  try {
    const value = decodeInput(field, raw)
    return Number(value) === Number(current)
  } catch {
    return false
  }
}

function ConfigField({ field, current, draft, onChange, onReset }) {
  const dirty = !sameValue(field, draft, current)
  const error = isError(current) ? current.error : ''
  return (
    <div className={`config-field ${dirty ? 'is-dirty' : ''}`.trim()}>
      <div className="config-field-head">
        <div>
          <div className="field-label">{field.label}</div>
          <code className="path-chip">{field.path}</code>
        </div>
        {dirty && <span className="dirty-tag">已修改</span>}
      </div>

      {field.kind === 'bool' ? (
        <div className="config-bool-row">
          <Toggle
            checked={draft !== undefined ? draft === 'true' : !isError(current) && Boolean(current)}
            onChange={(next) => onChange(next ? 'true' : 'false')}
            label={field.label}
          />
          <span className="config-current">
            当前 <strong>{displayValue(field, current)}</strong>
          </span>
        </div>
      ) : field.kind === 'enum' ? (
        <span className="input-wrap">
          <select
            className="input select"
            value={draft !== undefined ? draft : rawToInput(field, current)}
            onChange={(event) => onChange(event.target.value)}
          >
            {field.options.map((option) => (
              <option key={option.value} value={option.value}>
                {option.label}
              </option>
            ))}
          </select>
        </span>
      ) : (
        <span className="input-wrap">
          <input
            className="input"
            type="number"
            step={field.step || 'any'}
            value={draft !== undefined ? draft : rawToInput(field, current)}
            onChange={(event) => onChange(event.target.value)}
          />
          {field.unit && <span className="input-unit">{field.unit}</span>}
        </span>
      )}

      <div className="config-field-foot">
        <span className="config-current">
          当前 <strong>{displayValue(field, current)}</strong>
          {error && <span className="text-danger"> · {error}</span>}
        </span>
        {dirty && (
          <button type="button" className="link-btn" onClick={onReset}>
            撤销
          </button>
        )}
      </div>
      {field.hint && <p className="field-hint">{field.hint}</p>}
    </div>
  )
}

export default function ConfigPage() {
  const { status, telemetry, bench, run, read, write, workbench, saveConfiguration, flashState } = useDevice()
  const notify = useToast()
  const [values, setValues] = useState({})
  const [edits, setEdits] = useState({})
  const [loading, setLoading] = useState(false)
  const [busy, setBusy] = useState(false)
  const [restoreOpen, setRestoreOpen] = useState(false)
  const [flashDiff, setFlashDiff] = useState(null)
  const [saving, setSaving] = useState(false)
  const [advPath, setAdvPath] = useState('axis0.controller.config.pos_gain')
  const [advValue, setAdvValue] = useState('')
  const [advRead, setAdvRead] = useState('')
  const [advBusy, setAdvBusy] = useState(false)
  const axisState = toNumber(valueOf(telemetry, LIVE.state))
  const stateInfo = describeAxisState(axisState)
  const axisIdle = bench.idle && run?.status !== 'running'

  const allPaths = useMemo(
    () => [...CONFIG_FIELDS.map((field) => field.path), ...CALIBRATION_FIELDS.map((field) => field.path)],
    [],
  )

  const refresh = useCallback(async () => {
    if (status !== 'online') return
    setLoading(true)
    try {
      const result = await read(allPaths)
      setValues(result)
      setEdits({})
    } catch (err) {
      notify({ title: '读取配置失败', message: err?.message || String(err), tone: 'error' })
    } finally {
      setLoading(false)
    }
  }, [status, read, allPaths, notify])

  useEffect(() => {
    refresh()
  }, [refresh])

  const dirtyFields = CONFIG_FIELDS.filter((field) => {
    const draft = edits[field.path]
    return draft !== undefined && !sameValue(field, draft, values[field.path])
  })

  const induction = values['axis0.motor.config.phase_inductance']
  const resistance = values['axis0.motor.config.phase_resistance']
  const motorCalInvalid =
    isError(induction) ||
    induction === undefined ||
    induction === 'Infinity' ||
    !Number.isFinite(Number(induction)) ||
    Number(induction) <= 0

  const applyFields = async (fields) => {
    const changed = fields.filter((field) => {
      const draft = edits[field.path]
      return draft !== undefined && !sameValue(field, draft, values[field.path])
    })
    if (changed.length === 0) {
      notify({ title: '没有需要应用的修改', tone: 'info' })
      return
    }
    setBusy(true)
    try {
      const writes = []
      for (const field of changed) {
        const value = decodeInput(field, edits[field.path])
        writes.push({ path: field.path, value })
      }
      const results = await write(writes, '应用配置')
      const failed = results.find((item) => item.status !== 'ok')
      if (failed) throw new Error(`${failed.path}: ${failed.error}`)
      setValues((prev) => {
        const next = { ...prev }
        for (const item of results) next[item.path] = item.value
        return next
      })
      setEdits((prev) => {
        const next = { ...prev }
        for (const item of writes) delete next[item.path]
        return next
      })
      notify({
        title: `已应用 ${writes.length} 项参数`,
        message: '运行参数已生效；需要掉电保留时，请预览并保存到 Flash。',
        tone: 'ok',
      })
    } catch (err) {
      notify({ title: '应用失败', message: err?.message || String(err), tone: 'error' })
    } finally {
      setBusy(false)
    }
  }

  const restoreBaseline = async () => {
    setBusy(true)
    try {
      const results = await write(CONFIRMED_BASELINE, '恢复确认基线')
      const failed = results.filter((item) => item.status !== 'ok')
      if (failed.length) {
        throw new Error(
          `${failed.length} 项失败：` +
            failed.map((item) => `${item.path} (${item.error})`).join('；'),
        )
      }
      setRestoreOpen(false)
      notify({
        title: '确认基线已恢复',
        message: '已写回 §9.2 运行参数与实测 R/L。保存到 Flash 后才会掉电保留。',
        tone: 'ok',
      })
      await refresh()
    } catch (err) {
      notify({ title: '恢复失败', message: err?.message || String(err), tone: 'error' })
    } finally {
      setBusy(false)
    }
  }

  const previewFlash = async () => {
    try {
      const diff = await workbench('flash_preview')
      if (diff.length) setFlashDiff(diff)
      else notify({ title: '当前会话没有待保存的参数', tone: 'info' })
    } catch (err) {
      notify({ title: 'Flash 预览失败', message: err.message, tone: 'error' })
    }
  }

  const confirmFlash = async () => {
    setSaving(true)
    try {
      await saveConfiguration(flashDiff)
      setFlashDiff(null)
    } catch (err) {
      notify({ title: '无法确认保存请求', message: err.message, tone: 'error' })
    } finally {
      setSaving(false)
    }
  }

  const readAdvanced = async () => {
    setAdvBusy(true)
    try {
      const result = await read([advPath.trim()])
      const value = result[advPath.trim()]
      setAdvRead(isError(value) ? `错误：${value.error}` : JSON.stringify(value))
      setAdvValue(
        value === undefined || isError(value)
          ? ''
          : typeof value === 'string'
            ? value
            : String(value),
      )
    } catch (err) {
      notify({ title: '读取失败', message: err?.message || String(err), tone: 'error' })
    } finally {
      setAdvBusy(false)
    }
  }

  const writeAdvanced = async () => {
    const path = advPath.trim()
    if (!path) {
      notify({ title: '请输入属性路径', tone: 'warn' })
      return
    }
    let value
    try {
      value = parseLooseValue(advValue)
      if (typeof value === 'number' && !Number.isFinite(value)) {
        throw new Error('JSON 接口不能写入 Infinity；请使用命令台')
      }
    } catch (err) {
      notify({ title: '值无效', message: err?.message || String(err), tone: 'error' })
      return
    }
    setAdvBusy(true)
    try {
      const results = await write([{ path, value }], '高级属性写入')
      const failed = results.find((item) => item.status !== 'ok')
      if (failed) throw new Error(`${failed.path}: ${failed.error}`)
      notify({ title: '写入成功', message: `${path} = ${String(value)}`, tone: 'ok' })
      await refresh()
    } catch (err) {
      notify({ title: '写入失败', message: err?.message || String(err), tone: 'error' })
    } finally {
      setAdvBusy(false)
    }
  }

  return (
    <div className="page-stack">
      <section className="config-toolbar">
        <div>
          <div className="eyebrow">参数配置</div>
          <h2>常用参数与确认基线</h2>
          <p>
            修改后先“应用”，再“保存到 Flash”。带路径标签的字段与 ODrive 属性一一对应。
          </p>
        </div>
        <div className="config-toolbar-actions">
          {dirtyFields.length > 0 && (
            <Badge tone="warn">{dirtyFields.length} 项未应用</Badge>
          )}
          <Button
            variant="secondary"
            icon={RefreshCw}
            onClick={refresh}
            disabled={loading || status !== 'online'}
          >
            {loading ? '读取中…' : '刷新'}
          </Button>
          <Button
            variant="primary"
            icon={Save}
            onClick={() => applyFields(CONFIG_FIELDS)}
            disabled={busy || !axisIdle || dirtyFields.length === 0}
          >
            应用全部修改
          </Button>
          <Button variant="warning" icon={RotateCcw} onClick={() => setRestoreOpen(true)} disabled={busy || !axisIdle}>
            恢复确认基线
          </Button>
          <Button icon={Save} onClick={previewFlash} disabled={!axisIdle || busy || saving || dirtyFields.length > 0}>
            保存到 Flash
          </Button>
        </div>
      </section>
      {flashState && <p className="callout callout-info" role="status">{flashState}</p>}

      {axisState !== null && !axisIdle && (
        <div className="callout callout-warn">
          <RotateCcw size={16} />
          <span>
            当前轴状态为“{stateInfo.label}”。恢复基线会改写电机/控制器参数，
            请先用顶栏“停止轴 0 输出”把轴切到空闲。
          </span>
        </div>
      )}

      {motorCalInvalid && (
        <div className="callout callout-danger">
          <AlertTriangle size={16} />
          <span>
            相电感不是有效数值（当前 {displayValue({ kind: 'float', unit: 'H' }, induction)}）。
            这通常是上次电机校准失败留下的 Infinity，进闭环会立即报错。请恢复确认基线。
          </span>
          <Button size="sm" variant="danger" onClick={() => setRestoreOpen(true)} disabled={!axisIdle}>
            恢复
          </Button>
        </div>
      )}

      <div className="baseline-strip">
        {BASELINE_SUMMARY.map(([label, value]) => (
          <div className="baseline-item" key={label}>
            <span>{label}</span>
            <strong>{value}</strong>
          </div>
        ))}
        <div className="baseline-item baseline-state">
          <span>R / L</span>
          <strong>
            {displayValue({ kind: 'float', unit: 'Ω' }, resistance)} /{' '}
            {displayValue({ kind: 'float', unit: 'H' }, induction)}
          </strong>
        </div>
      </div>

      {CONFIG_SECTIONS.map((section) => {
        const sectionDirty = dirtyFields.filter((field) => field.section === section.id)
        return (
          <Card
            key={section.id}
            title={section.title}
            subtitle={section.description}
            actions={
              <Button
                size="sm"
                variant="secondary"
                icon={Save}
                onClick={() => applyFields(section.fields)}
                disabled={busy || sectionDirty.length === 0}
              >
                应用本节{sectionDirty.length ? `（${sectionDirty.length}）` : ''}
              </Button>
            }
          >
            <div className="config-grid">
              {section.fields.map((field) => (
                <ConfigField
                  key={field.path}
                  field={field}
                  current={values[field.path]}
                  draft={edits[field.path]}
                  onChange={(value) =>
                    setEdits((prev) => ({ ...prev, [field.path]: value }))
                  }
                  onReset={() =>
                    setEdits((prev) => {
                      const next = { ...prev }
                      delete next[field.path]
                      return next
                    })
                  }
                />
              ))}
            </div>
          </Card>
        )
      })}

      <Card
        title="电机校准值（只读）"
        subtitle="来自上次成功的电机校准；不是运行时可调参数。"
        actions={
          <Badge tone={motorCalInvalid ? 'danger' : 'ok'}>
            {motorCalInvalid ? '无效' : '有效'}
          </Badge>
        }
      >
        <div className="calib-grid">
          {CALIBRATION_FIELDS.map((field) => (
            <div className="calib-item" key={field.path}>
              <div className="field-label">{field.label}</div>
              <div className={`calib-value ${motorCalInvalid ? 'text-danger' : ''}`}>
                {displayValue(field, values[field.path])}
              </div>
              <code className="path-chip">{field.path}</code>
              <p className="field-hint">{field.hint}</p>
            </div>
          ))}
        </div>
        <div className="callout callout-info">
          <CheckCircle2 size={16} />
          <span>
            恢复确认基线会写回 R=0.11495Ω、L=15.49µH，并设置 pre_calibrated=True，
            不会重新让电机转动。
          </span>
        </div>
      </Card>

      <Card
        title="高级属性编辑"
        subtitle="用于访问未收录在常用字段里的标量属性。"
        actions={<Badge tone="info">谨慎操作</Badge>}
      >
        <div className="adv-grid">
          <label className="field">
            <span className="field-label">属性路径</span>
            <span className="input-wrap">
              <input
                className="input mono"
                value={advPath}
                onChange={(event) => setAdvPath(event.target.value)}
                placeholder="axis0.controller.config.pos_gain"
              />
            </span>
          </label>
          <div className="adv-actions">
            <Button variant="secondary" icon={Search} onClick={readAdvanced} disabled={advBusy}>
              读取
            </Button>
          </div>
          <label className="field">
            <span className="field-label">值</span>
            <span className="input-wrap">
              <input
                className="input mono"
                value={advValue}
                onChange={(event) => setAdvValue(event.target.value)}
                placeholder="280.0"
              />
            </span>
          </label>
          <div className="adv-actions">
            <Button variant="primary" icon={Save} onClick={writeAdvanced} disabled={advBusy}>
              写入
            </Button>
          </div>
        </div>
        {advRead && (
          <pre className="adv-result">
            <span className="muted">读取结果 </span>
            {advRead}
          </pre>
        )}
        <div className="callout callout-warn">
          <SlidersHorizontal size={16} />
          <span>
            写入前确认属性是标量、可写。批量读取会经过 20 秒超时的单个 WebSocket，不需要刷新页面。
          </span>
        </div>
      </Card>

      <ConfirmDialog open={Boolean(flashDiff)} title="核对并保存到 Flash"
        description="写入板卡后会重启。重连同一设备并读回一致后，工作台会确认保存。无 Z 相时重启后需重新做编码器偏置校准。"
        confirmLabel="保存并重启" busy={saving} requireCheck
        checkLabel="确认轴已停止，准备让板卡重启"
        onCancel={() => setFlashDiff(null)} onConfirm={confirmFlash}>
        <div className="bench-flash-diff">
          {flashDiff?.map(({ path, before, after }) => <div key={path}>
            <code>{path}</code><strong>{String(before)} → {String(after)}</strong>
          </div>)}
        </div>
      </ConfirmDialog>
      <ConfirmDialog
        open={restoreOpen}
        title="恢复已确认的基线配置？"
        description="写回 AGENTS.md §9.2 的低速默认配置，包括这台 X2212 的实测相电阻、相电感和制动设置。"
        confirmLabel="写入确认基线"
        tone="warning"
        requireCheck
        checkLabel="确认仍使用同一台 X2212 和 MKS FocEncoder，且 2 Ω / 50 W 制动电阻已接在 AUX"
        busy={busy}
        onCancel={() => setRestoreOpen(false)}
        onConfirm={restoreBaseline}
      >
        <div className="restore-list">
          <div><span>电流限制 / 校准电流</span><strong>1.0 A / 1.5 A</strong></div>
          <div><span>相电阻 / 相电感</span><strong>0.11495 Ω / 15.49 µH</strong></div>
          <div><span>位置 / 速度增益</span><strong>280 / 0.0035</strong></div>
          <div><span>轨迹速度 / 加减速</span><strong>0.1 圈/秒 / 0.1 圈/秒²</strong></div>
          <div><span>制动电阻</span><strong>2 Ω / 50 W · 启用</strong></div>
          <div><span>编码器</span><strong>ABZ · 16384 CPR</strong></div>
          <div><span>保护阈值</span><strong>过压 15 V / 欠压 9 V</strong></div>
        </div>
        <div className="callout callout-warn">
          <Terminal size={16} />
          <span>应用后在参数配置页保存到 Flash。重启后需做编码器偏置校准，再进入闭环。</span>
        </div>
      </ConfirmDialog>
    </div>
  )
}
