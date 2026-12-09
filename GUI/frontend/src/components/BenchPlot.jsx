import { useEffect, useRef } from 'react'
import { fmt } from '../utils/format'

const COLORS = ['#141414', '#666666']

function draw(canvas, rows, events, channels, cursor, minimumSpan) {
  const { width, height } = canvas.getBoundingClientRect()
  if (width < 10 || height < 10) return
  const scale = window.devicePixelRatio || 1
  canvas.width = Math.round(width * scale)
  canvas.height = Math.round(height * scale)
  const ctx = canvas.getContext('2d')
  ctx.setTransform(scale, 0, 0, scale, 0, 0)
  const left = 58, right = width - 12, top = 6, bottom = height - 20
  const start = rows[0]?.t ?? 0
  const span = Math.max(0.001, (rows.at(-1)?.t ?? 1) - start)
  const data = rows.flatMap((row) => channels.map(({ key }) => row[key])).filter(Number.isFinite)
  const low = data.length ? Math.min(...data) : 0
  const high = data.length ? Math.max(...data) : 1
  const middle = (high + low) / 2
  const spread = Math.max(minimumSpan, (high - low) * 1.2)
  const x = (t) => left + (right - left) * (t - start) / span
  const y = (v) => top + (bottom - top) * (0.5 - (v - middle) / spread)
  ctx.font = '11px ui-monospace, monospace'
  ctx.textAlign = 'right'
  ctx.fillStyle = '#545454'
  ctx.strokeStyle = '#dddddd'
  for (let i = 0; i <= 3; i++) {
    const yy = top + (bottom - top) * i / 3
    ctx.beginPath()
    ctx.moveTo(left, yy)
    ctx.lineTo(right, yy)
    ctx.stroke()
    ctx.fillText(fmt(middle + spread * (0.5 - i / 3), 4), left - 7, yy + 4)
  }
  ctx.textAlign = 'center'
  for (let i = 0; i <= 4; i++) {
    const t = start + span * i / 4
    ctx.fillText(`${fmt(t, 2)}s`, x(t), height - 4)
  }
  ctx.save()
  ctx.beginPath()
  ctx.rect(left, top, right - left, bottom - top)
  ctx.clip()
  for (const event of events) {
    if (event.t < start || event.t > start + span) continue
    const fault = /故障|保护|异常/.test(event.label)
    ctx.strokeStyle = fault ? '#1f1f1f' : '#959595'
    ctx.setLineDash(fault ? [5, 2, 1, 2] : [3, 3])
    ctx.beginPath()
    ctx.moveTo(x(event.t), top)
    ctx.lineTo(x(event.t), bottom)
    ctx.stroke()
  }
  channels.forEach(({ key, dashed }, index) => {
    ctx.beginPath()
    let last = null
    for (const row of rows) {
      if (!Number.isFinite(row[key])) { last = null; continue }
      if (last === null || row.t - last > Math.max(0.025, 3 * span / rows.length)) ctx.moveTo(x(row.t), y(row[key]))
      else ctx.lineTo(x(row.t), y(row[key]))
      last = row.t
    }
    ctx.setLineDash(dashed ? [5, 3] : [])
    ctx.strokeStyle = COLORS[index]
    ctx.lineWidth = 1.5
    ctx.stroke()
  })
  if (cursor !== null && cursor >= start && cursor <= start + span) {
    ctx.strokeStyle = '#181818'
    ctx.setLineDash([])
    ctx.beginPath()
    ctx.moveTo(x(cursor), top)
    ctx.lineTo(x(cursor), bottom)
    ctx.stroke()
  }
  ctx.restore()
}

export default function BenchPlot({ title, unit, rows, events, channels, cursor, setCursor, minimumSpan = 0.01 }) {
  const ref = useRef(null)
  useEffect(() => {
    const canvas = ref.current
    const render = () => draw(canvas, rows, events, channels, cursor, minimumSpan)
    const observer = new ResizeObserver(render)
    observer.observe(canvas)
    render()
    return () => observer.disconnect()
  }, [rows, events, channels, cursor, minimumSpan])
  const sample = cursor === null ? rows.at(-1)
    : rows.find((row) => row.t >= cursor) ?? rows.at(-1)
  return (
    <div className="bench-plot">
      <div className="bench-plot-label">
        <strong>{title} <small>{unit}</small></strong>
        <div className="bench-legend">
          {channels.map(({ key, label, dashed }, index) => (
            <span key={key} style={{ color: COLORS[index] }}>
              <i className={dashed ? 'is-dashed' : undefined} aria-hidden="true" />{label} {fmt(sample?.[key], 4)}
            </span>
          ))}
        </div>
      </div>
      <canvas ref={ref} role="img" aria-label={`${title}随时间变化`}
        onPointerMove={(event) => {
          if (!rows.length) return
          const { left, width } = event.currentTarget.getBoundingClientRect()
          const ratio = Math.max(0, Math.min(1, (event.clientX - left - 58) / (width - 70)))
          setCursor(rows[0].t + ratio * (rows.at(-1).t - rows[0].t))
        }}
        onPointerLeave={() => setCursor(null)} />
    </div>
  )
}
