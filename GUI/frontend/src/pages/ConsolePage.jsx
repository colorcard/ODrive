import { useEffect, useRef, useState } from 'react'
import { Eraser, Play, Terminal } from 'lucide-react'
import { useDevice } from '../hooks/useDevice'
import { Badge, Button, Card } from '../components/ui'
import { LIVE } from '../utils/paths'
import { parseLooseValue, stripOdrivePrefix } from '../utils/format'
import { decodeErrors } from '../utils/errors'

const HELP = [
  '支持 odrivetool 风格语法，odrv0. 前缀可省略：',
  '',
  '  axis0.controller.config.pos_gain             读取属性',
  '  axis0.controller.config.pos_gain = 280       写入属性',
  '  axis0.controller.move_incremental(0.1, false) 调用方法',
  '  axis0.requested_state = 1                    停止电机',
  '  dump_errors(odrv0)                           汇总并解码错误',
  '  save_configuration()                         保存并重启',
  '  help                                         显示本帮助',
].join('\n')

const QUICK = [
  { label: 'dump_errors', command: 'dump_errors(odrv0)' },
  { label: 'vbus_voltage', command: 'odrv0.vbus_voltage' },
  { label: 'is_ready', command: 'odrv0.axis0.encoder.is_ready' },
  { label: 'phase_inductance', command: 'odrv0.axis0.motor.config.phase_inductance' },
  { label: '停止', command: 'odrv0.axis0.requested_state = 1' },
  { label: 'help', command: 'help' },
]

function splitArgs(text) {
  const trimmed = text.trim()
  if (!trimmed) return []
  const parts = []
  let current = ''
  let quote = null
  for (const char of trimmed) {
    if (quote) {
      if (char === quote) quote = null
      else current += char
    } else if (char === '"' || char === "'") {
      quote = char
    } else if (char === ',') {
      parts.push(current.trim())
      current = ''
    } else {
      current += char
    }
  }
  if (current.trim() !== '' || trimmed.endsWith(',')) parts.push(current.trim())
  return parts.map(parseLooseValue)
}

function stringify(value) {
  if (value === undefined) return 'undefined'
  if (typeof value === 'string') return value
  try {
    return JSON.stringify(value, null, 2)
  } catch {
    return String(value)
  }
}

export default function ConsolePage() {
  const { read, write, command, saveConfiguration, logs, status } = useDevice()
  const [entries, setEntries] = useState([
    {
      id: 1,
      type: 'system',
      text: 'ODrive 命令台已就绪。输入 help 查看语法。所有读写都走同一条遥测 WebSocket。',
      time: new Date().toISOString(),
    },
  ])
  const [input, setInput] = useState('')
  const [history, setHistory] = useState([])
  const [historyIndex, setHistoryIndex] = useState(-1)
  const [busy, setBusy] = useState(false)
  const idRef = useRef(1)
  const scrollRef = useRef(null)

  const append = (type, text) => {
    idRef.current += 1
    setEntries((prev) => [
      ...prev.slice(-199),
      { id: idRef.current, type, text, time: new Date().toISOString() },
    ])
  }

  useEffect(() => {
    const node = scrollRef.current
    if (node) node.scrollTop = node.scrollHeight
  }, [entries])

  const dumpErrors = async () => {
    const paths = [LIVE.axisError, LIVE.motorError, LIVE.encoderError, LIVE.controllerError]
    const result = await read(paths)
    const telemetry = {}
    for (const [path, value] of Object.entries(result)) telemetry[path] = value
    const decoded = decodeErrors(telemetry)
    append(
      'output',
      paths
        .map((path) => `${path} = ${stringify(result[path])}`)
        .join('\n'),
    )
    if (decoded.total === 0) {
      append('system', '所有子系统错误位为 0。')
      return
    }
    append(
      'error',
      decoded.list
        .map(
          (error) =>
            `[${error.system}] ${error.name}\n  ${error.label}\n  排查：${error.hint}`,
        )
        .join('\n\n'),
    )
  }

  const execute = async (raw) => {
    const original = raw.trim()
    if (!original) return
    append('input', `> ${original}`)
    setHistory((prev) => [...prev, original])
    setHistoryIndex(-1)

    const text = stripOdrivePrefix(original)
    if (/^help$/i.test(text)) {
      append('system', HELP)
      return
    }
    if (/^dump_errors\s*\(.*\)$/i.test(text)) {
      await dumpErrors()
      return
    }
    if (/^save_configuration\s*\(\s*\)$/i.test(text)) {
      append('system', '正在保存配置。设备会重启，WebSocket 会短暂断开并在 5 秒后自动重连…')
      try {
        await saveConfiguration()
        append('system', '保存命令已发送，等待设备重启。')
      } catch (err) {
        append('error', err?.message || String(err))
      }
      return
    }

    const callMatch = text.match(/^([A-Za-z0-9_.]+)\s*\((.*)\)$/)
    if (callMatch) {
      const [, path, argsText] = callMatch
      try {
        const result = await command(path, splitArgs(argsText))
        append('output', `${path}() → ${stringify(result)}`)
      } catch (err) {
        append('error', `${path}() 调用失败：${err?.message || String(err)}`)
      }
      return
    }

    const assignMatch = text.match(/^([A-Za-z0-9_.]+)\s*=\s*(.+)$/)
    if (assignMatch) {
      const [, path, valueText] = assignMatch
      const value = parseLooseValue(valueText)
      if (typeof value === 'number' && !Number.isFinite(value)) {
        append('error', 'JSON 接口不能写入 Infinity。请通过参数页保持原值，或使用固件支持的有限值。')
        return
      }
      try {
        const results = await write([{ path, value }], `命令台写入 ${path}`)
        const failed = results.find((item) => item.status !== 'ok')
        if (failed) append('error', `${path} 写入失败：${failed.error}`)
        else append('output', `${path} = ${stringify(value)}  ✓`)
      } catch (err) {
        append('error', err?.message || String(err))
      }
      return
    }

    try {
      const result = await read([text])
      const value = result[text]
      if (value && typeof value === 'object' && 'error' in value) {
        append('error', `${text}: ${value.error}`)
      } else {
        append('output', `${text} = ${stringify(value)}`)
      }
    } catch (err) {
      append('error', err?.message || String(err))
    }
  }

  const submit = async (event) => {
    event.preventDefault()
    if (busy) return
    const value = input
    setInput('')
    setBusy(true)
    try {
      await execute(value)
    } finally {
      setBusy(false)
    }
  }

  const onKeyDown = (event) => {
    if (event.key === 'ArrowUp') {
      event.preventDefault()
      if (!history.length) return
      const next = historyIndex < 0 ? history.length - 1 : Math.max(0, historyIndex - 1)
      setHistoryIndex(next)
      setInput(history[next])
    } else if (event.key === 'ArrowDown') {
      event.preventDefault()
      if (historyIndex < 0) return
      const next = historyIndex + 1
      if (next >= history.length) {
        setHistoryIndex(-1)
        setInput('')
      } else {
        setHistoryIndex(next)
        setInput(history[next])
      }
    }
  }

  return (
    <div className="page-stack">
      <div className="console-layout">
        <Card
          title="命令台"
          subtitle="单 WebSocket 读写；支持读取、赋值、方法调用和错误汇总。"
          className="console-card"
          actions={
            <>
              <Badge tone={status === 'online' ? 'ok' : 'warn'} dot>
                {status === 'online' ? '在线' : '离线'}
              </Badge>
              <Button
                size="sm"
                variant="ghost"
                icon={Eraser}
                onClick={() => setEntries([])}
              >
                清屏
              </Button>
            </>
          }
        >
          <div className="quick-row">
            {QUICK.map((item) => (
              <button
                key={item.label}
                type="button"
                className="quick-chip"
                onClick={() => setInput(item.command)}
              >
                {item.label}
              </button>
            ))}
          </div>

          <div className="terminal" ref={scrollRef}>
            {entries.length === 0 && <div className="terminal-empty">屏幕已清空。输入 help 开始。</div>}
            {entries.map((entry) => (
              <div key={entry.id} className={`terminal-line terminal-${entry.type}`}>
                <span className="terminal-time">
                  {new Date(entry.time).toLocaleTimeString('zh-CN', { hour12: false })}
                </span>
                <pre>{entry.text}</pre>
              </div>
            ))}
          </div>

          <form className="console-input" onSubmit={submit}>
            <Terminal size={17} />
            <input
              className="input mono"
              value={input}
              onChange={(event) => setInput(event.target.value)}
              onKeyDown={onKeyDown}
              placeholder="odrv0.axis0.controller.config.pos_gain  /  help"
              spellCheck={false}
              autoComplete="off"
            />
            <Button type="submit" variant="primary" icon={Play} disabled={busy || !input.trim()}>
              执行
            </Button>
          </form>
          <p className="field-hint">
            方向键 ↑ ↓ 浏览历史；`odrv0.` 前缀可省略。写入不自动保存到 Flash。
          </p>
        </Card>

        <Card
          title="操作日志"
          subtitle="界面内所有写参数、切换状态和校准操作都会记录在这里。"
          className="log-card"
          actions={<Badge tone="info">{logs.length}</Badge>}
        >
          <div className="log-list">
            {logs.length === 0 && <div className="muted">还没有操作记录。</div>}
            {[...logs].reverse().slice(0, 40).map((entry) => (
              <div className={`log-row log-${entry.level}`} key={entry.id}>
                <div className="log-head">
                  <span className="log-level">{entry.level}</span>
                  <span className="log-time">
                    {new Date(entry.time).toLocaleTimeString('zh-CN', { hour12: false })}
                  </span>
                </div>
                <div className="log-text">{entry.text}</div>
                {entry.detail && <pre className="log-detail">{entry.detail}</pre>}
              </div>
            ))}
          </div>
        </Card>
      </div>

      <Card title="语法速查" subtitle="与 odrivetool 的常用写法一致。">
        <div className="syntax-grid">
          <pre>{`# 读取\nodrv0.vbus_voltage\nodrv0.axis0.encoder.pos_estimate\n\n# 写入\nodrv0.axis0.requested_state = 1\nodrv0.axis0.motor.config.current_lim = 1.0`}</pre>
          <pre>{`# 调用方法\nodrv0.axis0.controller.move_incremental(0.1, false)\nodrv0.axis0.controller.move_incremental(-0.1, true)\n\n# 保存\ndump_errors(odrv0)\nsave_configuration()`}</pre>
        </div>
        <div className="callout callout-warn">
          <Terminal size={16} />
          <span>
            命令台直接写设备属性，不经过参数页校验。改电流、电压、编码器模式或校准参数前，确认机械与电源处于安全状态。
          </span>
        </div>
      </Card>
    </div>
  )
}
