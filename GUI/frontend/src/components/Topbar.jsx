import { useDevice } from '../hooks/useDevice'
import { Badge } from './ui'
import { AxisStateTag, StopAxisButton } from './AxisControls'
import { MODE_LABELS } from '../utils/benchState'

const PAGE_META = {
  dashboard: { title: '总览', subtitle: '设备状态、母线、电流、错误与快速操作' },
  charts: { title: '实时曲线', subtitle: '母线电压、相电流、转速、位置与温度趋势' },
  control: { title: '电机工作台' },
  config: { title: '参数配置', subtitle: '常用参数、确认基线恢复与高级属性编辑' },
  console: { title: '命令台', subtitle: 'odrivetool 风格读写调用与操作日志' },
}

const STATUS_LABEL = {
  online: '设备在线',
  connecting: '正在连接',
  reconnecting: '正在重连',
  rebooting: '设备重启中',
  offline: '设备离线',
}

export default function Topbar({ page }) {
  const { status, serial, devices, bench, run } = useDevice()
  const meta = PAGE_META[page] || PAGE_META.dashboard

  return (
    <header className="topbar">
      <div className="topbar-title">
        <h1>{meta.title}</h1>
        {meta.subtitle && <p>{meta.subtitle}</p>}
      </div>
      <div className="topbar-actions">
        {devices.some((device) => device.serial_number === serial && device.mock) && <Badge tone="warn">模拟设备</Badge>}
        {serial && <AxisStateTag bench={bench} prefix="轴 0" />}
        {serial && <span className="bench-top-mode">{(bench.online && MODE_LABELS[bench.mode]) || '模式未知'}</span>}
        {run?.status === 'running' && <Badge tone="info">{run.phase}</Badge>}
        <div className={`conn-pill conn-${status}`}>
          <span className={`status-dot status-${status}`} />
          <span>{STATUS_LABEL[status] || status}</span>
          {serial && <span className="conn-serial">…{String(serial).slice(-6)}</span>}
        </div>
        {serial && <StopAxisButton />}
      </div>
    </header>
  )
}
