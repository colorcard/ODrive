import { useEffect, useMemo, useRef } from 'react'
import { fmt } from '../utils/format'

const GRID = '#e6e6e6'
const AXIS = '#949494'
const SURFACE = '#ffffff'

function drawChart(canvas, data, color, domain, digits) {
  const rect = canvas.getBoundingClientRect()
  const dpr = window.devicePixelRatio || 1
  const width = Math.max(10, rect.width)
  const height = Math.max(10, rect.height)
  canvas.width = Math.round(width * dpr)
  canvas.height = Math.round(height * dpr)
  const ctx = canvas.getContext('2d')
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0)
  ctx.clearRect(0, 0, width, height)
  ctx.fillStyle = SURFACE
  ctx.fillRect(0, 0, width, height)

  const padding = { left: 54, right: 10, top: 8, bottom: 6 }
  const plotWidth = width - padding.left - padding.right
  const plotHeight = height - padding.top - padding.bottom
  if (plotWidth <= 0 || plotHeight <= 0) return

  const values = data.filter((value) => Number.isFinite(value))
  let lo
  let hi
  if (domain) {
    ;[lo, hi] = domain
  } else {
    lo = values.length ? Math.min(...values) : 0
    hi = values.length ? Math.max(...values) : 1
    if (hi - lo < 0.001) {
      const center = (hi + lo) / 2 || 0
      const spread = Math.max(Math.abs(center) * 0.02, 0.01)
      lo = center - spread
      hi = center + spread
    } else {
      const spread = (hi - lo) * 0.12
      lo -= spread
      hi += spread
    }
  }

  ctx.strokeStyle = GRID
  ctx.lineWidth = 1
  ctx.font = '11px ui-monospace, SFMono-Regular, Menlo, monospace'
  ctx.fillStyle = AXIS
  ctx.textAlign = 'right'
  ctx.textBaseline = 'middle'
  for (let i = 0; i <= 4; i += 1) {
    const y = padding.top + (plotHeight * i) / 4
    ctx.beginPath()
    ctx.moveTo(padding.left, y)
    ctx.lineTo(width - padding.right, y)
    ctx.stroke()
    const value = hi - ((hi - lo) * i) / 4
    ctx.fillText(fmt(value, digits), padding.left - 7, y)
  }

  const count = data.length
  if (count < 2) return
  const xFor = (index) => padding.left + (plotWidth * index) / (count - 1)
  const yFor = (value) => padding.top + plotHeight * (1 - (value - lo) / (hi - lo))

  ctx.beginPath()
  let started = false
  data.forEach((value, index) => {
    if (!Number.isFinite(value)) {
      started = false
      return
    }
    const x = xFor(index)
    const y = yFor(value)
    if (!started) {
      ctx.moveTo(x, y)
      started = true
    } else {
      ctx.lineTo(x, y)
    }
  })
  ctx.strokeStyle = color
  ctx.lineWidth = 2
  ctx.lineJoin = 'round'
  ctx.stroke()

  // Area fill under the last continuous segment.
  const lastIndex = [...data].reverse().findIndex((value) => Number.isFinite(value))
  if (lastIndex >= 0) {
    const end = count - 1 - lastIndex
    let start = end
    while (start > 0 && Number.isFinite(data[start - 1])) start -= 1
    ctx.beginPath()
    ctx.moveTo(xFor(start), yFor(data[start]))
    for (let i = start + 1; i <= end; i += 1) ctx.lineTo(xFor(i), yFor(data[i]))
    ctx.lineTo(xFor(end), padding.top + plotHeight)
    ctx.lineTo(xFor(start), padding.top + plotHeight)
    ctx.closePath()
    ctx.fillStyle = `${color}18`
    ctx.fill()

    ctx.beginPath()
    ctx.arc(xFor(end), yFor(data[end]), 3.2, 0, Math.PI * 2)
    ctx.fillStyle = color
    ctx.fill()
  }
}

export default function TrendChart({
  title,
  unit,
  color = '#616161',
  data = [],
  digits = 2,
  height = 150,
  domain,
  footer,
}) {
  const canvasRef = useRef(null)

  const finite = useMemo(() => data.filter((value) => Number.isFinite(value)), [data])
  const current = data.length ? data[data.length - 1] : null
  const min = finite.length ? Math.min(...finite) : null
  const max = finite.length ? Math.max(...finite) : null

  useEffect(() => {
    const canvas = canvasRef.current
    if (!canvas) return undefined
    let frame = 0
    const render = () => drawChart(canvas, data, color, domain, digits)
    frame = requestAnimationFrame(render)
    const onResize = () => {
      cancelAnimationFrame(frame)
      frame = requestAnimationFrame(render)
    }
    window.addEventListener('resize', onResize)
    return () => {
      cancelAnimationFrame(frame)
      window.removeEventListener('resize', onResize)
    }
  }, [data, color, domain, digits])

  return (
    <div className="trend">
      <div className="trend-head">
        <div className="trend-title">
          <span className="trend-swatch" style={{ background: color }} />
          {title}
        </div>
        <div className="trend-current">
          {fmt(current, digits)} <span className="trend-unit">{unit}</span>
        </div>
      </div>
      <div className="trend-canvas" style={{ height }}>
        <canvas ref={canvasRef} />
        {finite.length === 0 && <div className="trend-empty">等待遥测数据…</div>}
      </div>
      <div className="trend-foot">
        <span>最小 {fmt(min, digits)} {unit}</span>
        <span>最大 {fmt(max, digits)} {unit}</span>
        {footer && <span>{footer}</span>}
      </div>
    </div>
  )
}
