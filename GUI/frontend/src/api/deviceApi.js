// REST helpers for discovery and lifecycle, plus the single telemetry socket
// that carries live data and all read/write/command requests.

const REQUEST_TIMEOUT_MS = 20000

export async function listDevices() {
  const res = await fetch('/api/devices', { headers: { Accept: 'application/json' } })
  if (!res.ok) {
    let detail = ''
    try {
      const body = await res.json()
      detail = body.error || ''
    } catch {
      detail = ''
    }
    throw new Error(detail || `设备扫描失败（HTTP ${res.status}）`)
  }
  return res.json()
}

export async function fetchBackendVersion() {
  const res = await fetch('/api/backend/version')
  if (!res.ok) throw new Error(`HTTP ${res.status}`)
  return res.json()
}

export async function shutdownBackend() {
  await fetch('/api/shutdown', { method: 'POST' })
}

export function sendHeartbeat() {
  fetch('/api/heartbeat', { method: 'POST' }).catch(() => {})
}

export class DeviceSocket {
  constructor(serial, handlers = {}) {
    this.serial = serial
    this.handlers = handlers
    this.ws = null
    this.status = 'offline'
    this.closedByUser = false
    this.paths = []
    this.intervalMs = 250
    this.pending = new Map()
    this.nextId = 1
    this.retry = 0
    this.retryTimer = null
    this.pingTimer = null
  }

  _emitStatus(status, detail) {
    this.status = status
    this.handlers.onStatus?.(status, detail)
  }

  _url() {
    const proto = window.location.protocol === 'https:' ? 'wss:' : 'ws:'
    return `${proto}//${window.location.host}/api/devices/${encodeURIComponent(this.serial)}/telemetry`
  }

  connect() {
    this.closedByUser = false
    clearTimeout(this.retryTimer)
    this._open()
  }

  _open() {
    this._emitStatus(this.retry > 0 ? 'reconnecting' : 'connecting')
    let ws
    try {
      ws = new WebSocket(this._url())
    } catch (err) {
      this._emitStatus('offline', String(err))
      this._scheduleReconnect()
      return
    }
    this.ws = ws

    ws.onopen = () => {
      if (this.ws !== ws) return
      this.retry = 0
      this._emitStatus('online')
      if (this.paths.length) {
        this._send({ action: 'subscribe', paths: this.paths, interval_ms: this.intervalMs })
      }
      clearInterval(this.pingTimer)
      this.pingTimer = setInterval(() => {
        if (ws.readyState === WebSocket.OPEN) ws.send(JSON.stringify({ action: 'ping' }))
      }, 15000)
    }

    ws.onmessage = (event) => {
      if (this.ws !== ws) return
      let msg
      try {
        msg = JSON.parse(event.data)
      } catch {
        return
      }
      if (msg.id != null && this.pending.has(msg.id)) {
        const { resolve, reject, timer } = this.pending.get(msg.id)
        clearTimeout(timer)
        this.pending.delete(msg.id)
        if (msg.ok) resolve(msg.result)
        else reject(new Error(msg.error || '设备请求失败'))
        return
      }
      if (msg.data) {
        this.handlers.onData?.(msg.data, msg.timestamp)
      }
    }

    ws.onerror = () => {
      // onclose follows; do not double-report.
    }

    ws.onclose = (event) => {
      if (this.ws !== ws) return
      clearInterval(this.pingTimer)
      for (const { reject, timer } of this.pending.values()) {
        clearTimeout(timer)
        reject(new Error('设备连接已断开'))
      }
      this.pending.clear()
      if (this.closedByUser) {
        this._emitStatus('offline')
      } else {
        this._emitStatus('reconnecting', event.reason || '')
        this._scheduleReconnect()
      }
    }
  }

  _scheduleReconnect() {
    if (this.closedByUser) return
    clearTimeout(this.retryTimer)
    const delay = Math.min(800 + this.retry * 600, 4000)
    this.retry += 1
    this.retryTimer = setTimeout(() => {
      if (!this.closedByUser) this._open()
    }, delay)
  }

  _send(payload) {
    if (!this.ws || this.ws.readyState !== WebSocket.OPEN) {
      throw new Error('设备未连接')
    }
    this.ws.send(JSON.stringify(payload))
  }

  subscribe(paths, intervalMs = this.intervalMs) {
    this.paths = [...new Set(paths)]
    this.intervalMs = intervalMs
    if (this.ws?.readyState === WebSocket.OPEN) {
      this._send({ action: 'subscribe', paths: this.paths, interval_ms: intervalMs })
    }
  }

  request(action, payload = {}, timeoutMs = REQUEST_TIMEOUT_MS) {
    const id = this.nextId++
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(id)
        reject(new Error('设备请求超时'))
      }, timeoutMs)
      this.pending.set(id, { resolve, reject, timer })
      try {
        this._send({ ...payload, action, id })
      } catch (err) {
        clearTimeout(timer)
        this.pending.delete(id)
        reject(err)
      }
    })
  }

  read(paths) {
    return this.request('read', { paths })
  }

  write(writes) {
    return this.request('write', { writes })
  }

  command(path, args = []) {
    return this.request('command', { path, args })
  }

  close() {
    this.closedByUser = true
    clearTimeout(this.retryTimer)
    clearInterval(this.pingTimer)
    const ws = this.ws
    this.ws = null
    if (ws) {
      try {
        ws.close()
      } catch {
        // ignore
      }
    }
    this._emitStatus('offline')
  }
}
