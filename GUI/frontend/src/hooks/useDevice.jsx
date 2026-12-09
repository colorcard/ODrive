/* eslint-disable react-refresh/only-export-components */
import {
  createContext,
  useCallback,
  useContext,
  useEffect,
  useMemo,
  useRef,
  useState,
} from 'react'
import {
  DeviceSocket,
  fetchBackendVersion,
  listDevices,
  sendHeartbeat,
} from '../api/deviceApi'
import { TELEMETRY_PATHS } from '../utils/paths'
import { toNumber } from '../utils/format'
import { benchState } from '../utils/benchState'

const DeviceContext = createContext(null)

const MAX_LOGS = 400
const MAX_HISTORY = 900

const EMPTY_HISTORY = {
  t: [],
  vbus: [],
  ibus: [],
  iq: [],
  vel: [],
  pos: [],
  posSetpoint: [],
  velSetpoint: [],
  iqSetpoint: [],
  fet: [],
  motor: [],
}

function pushSample(series, value, max) {
  const next = [...series, value]
  if (next.length > max) next.shift()
  return next
}

export function DeviceProvider({ children }) {
  const [devices, setDevices] = useState([])
  const [discovering, setDiscovering] = useState(true)
  const [scanError, setScanError] = useState('')
  const [serial, setSerial] = useState(null)
  const [status, setStatus] = useState('offline')
  const [statusDetail, setStatusDetail] = useState('')
  const [telemetry, setTelemetry] = useState({})
  const [history, setHistory] = useState(EMPTY_HISTORY)
  const [lastUpdate, setLastUpdate] = useState(0)
  const [logs, setLogs] = useState([])
  const [backendVersion, setBackendVersion] = useState('')
  const [clock, setClock] = useState(Date.now())
  const [run, setRun] = useState(null)
  const [faultRecord, setFaultRecord] = useState(null)
  const [flashState, setFlashState] = useState('')
  const pendingFlash = useRef(null)

  const socketRef = useRef(null)
  const serialRef = useRef(null)
  const statusRef = useRef('offline')
  const logIdRef = useRef(0)
  const rebootTimerRef = useRef(null)
  const bootedRef = useRef(false)

  const pushLog = useCallback((level, text, detail = '') => {
    logIdRef.current += 1
    const entry = {
      id: logIdRef.current,
      time: new Date().toISOString(),
      level,
      text,
      detail,
    }
    setLogs((prev) => [...prev.slice(-(MAX_LOGS - 1)), entry])
  }, [])

  const handleData = useCallback((data, timestamp) => {
    setTelemetry((prev) => ({ ...prev, ...data }))
    setLastUpdate(Date.now())
    setHistory((prev) => ({
      t: pushSample(prev.t, timestamp || Date.now(), MAX_HISTORY),
      vbus: pushSample(prev.vbus, toNumber(data.vbus_voltage), MAX_HISTORY),
      ibus: pushSample(prev.ibus, toNumber(data.ibus), MAX_HISTORY),
      iq: pushSample(prev.iq, data['axis0.motor.is_armed'] === true
        ? toNumber(data['axis0.motor.current_control.Iq_measured']) : null, MAX_HISTORY),
      vel: pushSample(prev.vel, toNumber(data['axis0.encoder.vel_estimate']), MAX_HISTORY),
      pos: pushSample(prev.pos, toNumber(data['axis0.encoder.pos_estimate']), MAX_HISTORY),
      posSetpoint: pushSample(prev.posSetpoint, toNumber(data['axis0.controller.pos_setpoint']), MAX_HISTORY),
      velSetpoint: pushSample(prev.velSetpoint, toNumber(data['axis0.controller.vel_setpoint']), MAX_HISTORY),
      iqSetpoint: pushSample(prev.iqSetpoint, data['axis0.motor.is_armed'] === true
        ? toNumber(data['axis0.motor.current_control.Iq_setpoint']) : null, MAX_HISTORY),
      fet: pushSample(prev.fet, toNumber(data['axis0.motor.fet_thermistor.temperature']), MAX_HISTORY),
      motor: pushSample(prev.motor, toNumber(data['axis0.motor.motor_thermistor.temperature']), MAX_HISTORY),
    }))
  }, [])

  const handleStatus = useCallback(
    (nextStatus, detail) => {
      const previous = statusRef.current
      statusRef.current = nextStatus
      setStatus(nextStatus)
      setStatusDetail(detail || '')
      if (nextStatus === 'online' && previous !== 'online') {
        pushLog('ok', '设备连接成功，遥测已开始')
      } else if (nextStatus === 'reconnecting' && previous === 'online') {
        pushLog('warn', '设备连接中断，正在自动重连…')
      }
    },
    [pushLog],
  )

  const connect = useCallback(
    (targetSerial) => {
      if (!targetSerial) return
      clearTimeout(rebootTimerRef.current)
      socketRef.current?.close()
      if (serialRef.current !== targetSerial) setFaultRecord(null)
      setSerial(targetSerial)
      serialRef.current = targetSerial
      setTelemetry({})
      setRun(null)
      setHistory(EMPTY_HISTORY)
      setLastUpdate(0)
      setStatus('connecting')
      statusRef.current = 'connecting'
      const socket = new DeviceSocket(targetSerial, {
        onData: handleData,
        onStatus: handleStatus,
      })
      socket.subscribe(TELEMETRY_PATHS, 250)
      socketRef.current = socket
      socket.connect()
    },
    [handleData, handleStatus],
  )

  const discover = useCallback(
    async ({ autoConnect = false } = {}) => {
      setDiscovering(true)
      setScanError('')
      try {
        const found = await listDevices()
        setDevices(found)
        if (autoConnect && found.length === 1) {
          connect(found[0].serial_number)
        }
        return found
      } catch (err) {
        const raw = err?.message || String(err)
        const message = /fetch|network|load failed/i.test(raw)
          ? '无法连接本地后端服务。请确认 ./GUI/start.sh 正在运行。'
          : raw
        setScanError(message)
        pushLog('error', '设备扫描失败', message)
        return []
      } finally {
        setDiscovering(false)
      }
    },
    [connect, pushLog],
  )

  const disconnect = useCallback(() => {
    clearTimeout(rebootTimerRef.current)
    socketRef.current?.close()
    socketRef.current = null
    setSerial(null)
    serialRef.current = null
    setTelemetry({})
    setHistory(EMPTY_HISTORY)
    setLastUpdate(0)
    setStatus('offline')
    statusRef.current = 'offline'
  }, [])

  const reconnect = useCallback(async function scanSameDevice() {
    const target = serialRef.current
    if (!target) return
    clearTimeout(rebootTimerRef.current)
    socketRef.current?.close()
    socketRef.current = null
    setStatus('connecting')
    statusRef.current = 'connecting'
    pushLog('info', '重新扫描并连接设备…')
    try {
      const found = await listDevices()
      setDevices(found)
      const match = found.find((item) => String(item.serial_number) === String(target))
      if (!match) throw new Error('未找到设备，请检查 DC 电源、USB 数据线和 DFU 拨码')
      connect(match.serial_number)
    } catch (err) {
      const message = err?.message || String(err)
      const flash = pendingFlash.current
      if (flash?.serial === target) {
        if (Date.now() < flash.deadline && serialRef.current === target) {
          setStatus('rebooting')
          statusRef.current = 'rebooting'
          rebootTimerRef.current = setTimeout(scanSameDevice, 1300)
          return
        }
        pendingFlash.current = null
        setFlashState('保存未核实 · 重启后未找到原设备')
      }
      setStatus('offline')
      statusRef.current = 'offline'
      setStatusDetail(message)
      pushLog('error', '重新连接失败', message)
    }
  }, [connect, pushLog])

  const read = useCallback(async (paths) => {
    if (!socketRef.current) throw new Error('设备未连接')
    return socketRef.current.read(paths)
  }, [])

  const write = useCallback(
    async (writes, label = '写入参数') => {
      if (!socketRef.current) throw new Error('设备未连接')
      const results = await socketRef.current.write(writes)
      const failed = results.filter((item) => item.status !== 'ok')
      if (failed.length) {
        pushLog(
          'error',
          `${label}：${failed.length} 项失败`,
          failed.map((item) => `${item.path}: ${item.error}`).join('\n'),
        )
      } else {
        pushLog(
          'ok',
          `${label}：${writes.length} 项已写入`,
          writes.map((item) => `${item.path} = ${String(item.value)}`).join('\n'),
        )
      }
      return results
    },
    [pushLog],
  )

  const command = useCallback(
    async (path, args = []) => {
      if (!socketRef.current) throw new Error('设备未连接')
      const result = await socketRef.current.command(path, args)
      pushLog('ok', `调用 ${path}`)
      return result
    },
    [pushLog],
  )

  const workbench = useCallback(async (operation, extra = {}) => {
    const socket = socketRef.current
    if (!socket || statusRef.current !== 'online') throw new Error('设备未连接')
    const result = await socket.request('workbench', { operation, ...extra })
    if (operation === 'test' || operation === 'record') setRun(result)
    if (operation === 'clear') {
      setFaultRecord(result)
      pushLog(result.cleared ? 'ok' : 'warn', result.cleared ? '故障已清除，现场已记录' : '清错未确认，现场已记录',
        JSON.stringify(result.before, null, 2))
    }
    return result
  }, [pushLog])

  const stopAxis = useCallback(async () => {
    pushLog('warn', '停止输出已请求')
    await workbench('stop')
    pushLog('ok', '已读回空闲和断使能')
  }, [pushLog, workbench])

  const saveConfiguration = useCallback(async (expected) => {
    if (!expected?.length) throw new Error('请在参数配置页预览待保存差异')
    const socket = socketRef.current
    await workbench('flash_save', { expected })
    pendingFlash.current = { expected, deadline: Date.now() + 18000, serial: serialRef.current }
    setFlashState('等待同一设备重连并核对')
    socket.close()
    socketRef.current = null
    setStatus('rebooting')
    statusRef.current = 'rebooting'
    clearTimeout(rebootTimerRef.current)
    rebootTimerRef.current = setTimeout(reconnect, 2800)
  }, [reconnect, workbench])

  useEffect(() => {
    const timer = setInterval(() => setClock(Date.now()), 300)
    return () => clearInterval(timer)
  }, [])

  useEffect(() => {
    if (status !== 'online' || !serial) return
    let closed = false
    workbench('fault_record').then((record) => { if (!closed) setFaultRecord(record) }).catch(() => {})
    let pending = false
    const update = async () => {
      if (pending) return
      pending = true
      try {
        const current = await workbench('run_status')
        if (!closed) setRun(current)
      } catch {
        // A reconnect owns recovery; the backend cancels on socket loss.
      } finally {
        pending = false
      }
    }
    update()
    const timer = setInterval(update, 400)
    return () => { closed = true; clearInterval(timer) }
  }, [status, serial, workbench])

  useEffect(() => {
    const flash = pendingFlash.current
    if (!flash || flash.serial !== serial || status !== 'online' || !lastUpdate) return
    pendingFlash.current = null
    workbench('flash_verify', { expected: flash.expected }).then(({ verified }) => {
      setFlashState(`已重启并核对 ${verified} 项 · 请校准编码器偏置`)
      pushLog('ok', 'Flash 保存已读回确认')
    }).catch((err) => {
      setFlashState(`保存未核实 · ${err.message}`)
      pushLog('error', 'Flash 保存未核实', err.message)
    })
  }, [lastUpdate, status, serial, workbench, pushLog])

  const fresh = lastUpdate > 0 && clock - lastUpdate < 1600
  const bench = useMemo(() => benchState(telemetry, status, fresh), [telemetry, status, fresh])

  // Initial discovery + backend version. Only once, even under StrictMode.
  useEffect(() => {
    if (bootedRef.current) return
    bootedRef.current = true
    fetchBackendVersion()
      .then((data) => setBackendVersion(data.backend_version || ''))
      .catch(() => {})
    discover({ autoConnect: true })
  }, [discover])

  // The standalone backend exits when the UI stops sending heartbeats.
  useEffect(() => {
    sendHeartbeat()
    const timer = setInterval(sendHeartbeat, 5000)
    return () => clearInterval(timer)
  }, [])

  useEffect(() => {
    return () => {
      clearTimeout(rebootTimerRef.current)
      socketRef.current?.close()
    }
  }, [])

  const value = useMemo(
    () => ({
      devices,
      discovering,
      scanError,
      serial,
      status,
      statusDetail,
      telemetry,
      history,
      lastUpdate,
      logs,
      backendVersion,
      discover,
      connect,
      disconnect,
      reconnect,
      read,
      write,
      command,
      saveConfiguration,
      bench, run, faultRecord, flashState, workbench, stopAxis,
      pushLog,
    }),
    [
      devices,
      discovering,
      scanError,
      serial,
      status,
      statusDetail,
      telemetry,
      history,
      lastUpdate,
      logs,
      backendVersion,
      discover,
      connect,
      disconnect,
      reconnect,
      read,
      write,
      command,
      saveConfiguration,
      bench, run, faultRecord, flashState, workbench, stopAxis,
      pushLog,
    ],
  )

  return <DeviceContext.Provider value={value}>{children}</DeviceContext.Provider>
}

export function useDevice() {
  const context = useContext(DeviceContext)
  if (!context) throw new Error('useDevice must be used inside DeviceProvider')
  return context
}
