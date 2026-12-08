// Formatting helpers shared by every page.

export function valueOf(telemetry, path) {
  if (!telemetry) return undefined
  const value = telemetry[path]
  if (value && typeof value === 'object' && 'error' in value) return undefined
  return value
}

export function isErrorValue(telemetry, path) {
  const value = telemetry?.[path]
  return Boolean(value && typeof value === 'object' && 'error' in value)
}

export function toNumber(value) {
  if (value === null || value === undefined || value === '') return null
  if (value === 'Infinity') return Infinity
  if (value === '-Infinity') return -Infinity
  const num = Number(value)
  return Number.isFinite(num) ? num : null
}

export function fmt(value, digits = 2) {
  if (value === null || value === undefined) return '—'
  if (value === 'Infinity') return '∞'
  if (value === '-Infinity') return '-∞'
  const num = typeof value === 'number' ? value : Number(value)
  if (!Number.isFinite(num)) return '—'
  const abs = Math.abs(num)
  let text
  if (abs !== 0 && abs < 0.001) text = num.toExponential(2)
  else if (abs >= 1000) text = num.toFixed(0)
  else text = num.toFixed(digits)
  if (text.includes('.') && !text.includes('e')) {
    text = text.replace(/\.?0+$/, '')
  }
  return text === '-0' ? '0' : text
}

export function fmtInt(value) {
  const num = toNumber(value)
  if (num === null) return '—'
  return Math.round(num).toLocaleString('zh-CN')
}

export function fmtWithUnit(value, unit, digits = 2) {
  const text = fmt(value, digits)
  if (text === '—' || !unit) return text
  return `${text} ${unit}`
}

export function pct(value, min, max) {
  if (value === null || !Number.isFinite(value)) return 0
  const span = max - min
  if (span === 0) return 0
  return Math.min(100, Math.max(0, ((value - min) / span) * 100))
}

export function stripOdrivePrefix(path) {  return String(path || '')
    .trim()
    .replace(/^(odrv0|dev0|odrive)\./, '')
}

export function parseLooseValue(raw) {
  const text = String(raw).trim()
  if (text === 'true') return true
  if (text === 'false') return false
  if (text === 'null') return null
  if (text === '∞' || text === 'Infinity' || text === 'inf') return Infinity
  if (text === '-∞' || text === '-Infinity' || text === '-inf') return -Infinity
  if (
    (text.startsWith('"') && text.endsWith('"')) ||
    (text.startsWith("'") && text.endsWith("'"))
  ) {
    return text.slice(1, -1)
  }
  const num = Number(text)
  if (text !== '' && Number.isFinite(num)) return num
  return text
}

// Device floats carry binary noise (0.004999999888…, 0.2000000029…). Use a
// compact representation in editable number inputs without changing the value
// that is actually written on apply.
export function toInputText(value) {
  if (value === null || value === undefined) return ''
  if (typeof value === 'boolean') return String(value)
  if (typeof value === 'string') return value
  const num = Number(value)
  if (!Number.isFinite(num)) return String(value)
  if (Number.isInteger(num)) return String(num)
  if (Math.abs(num) < 0.001) {
    return num.toExponential(6).replace(/\.?0+e/, 'e')
  }
  return String(Number(num.toPrecision(6)))
}
