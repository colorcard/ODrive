import { useState } from 'react'
import {
  Activity,
  Gauge,
  Gamepad2,
  LogOut,
  Power,
  RefreshCw,
  SlidersHorizontal,
  Terminal,
} from 'lucide-react'
import { useDevice } from '../hooks/useDevice'
import { shutdownBackend } from '../api/deviceApi'
import { Button, ConfirmDialog } from './ui'
import { fmt, valueOf } from '../utils/format'
import { LIVE } from '../utils/paths'

const NAV = [
  { group: '调试', items: [{ id: 'control', label: '电机工作台', icon: Gamepad2 }] },
  {
    group: '监控',
    items: [
      { id: 'dashboard', label: '总览', icon: Gauge },
      { id: 'charts', label: '实时曲线', icon: Activity },
    ],
  },
  {
    group: '控制',
    items: [
      { id: 'config', label: '参数配置', icon: SlidersHorizontal },
    ],
  },
  {
    group: '工具',
    items: [{ id: 'console', label: '命令台', icon: Terminal }],
  },
]

const STATUS_LABEL = {
  online: '在线',
  connecting: '连接中',
  reconnecting: '重连中',
  rebooting: '重启中',
  offline: '离线',
}

export default function Sidebar({ page, onNavigate }) {
  const { serial, status, devices, telemetry, reconnect, backendVersion, bench, run } = useDevice()
  const [quitOpen, setQuitOpen] = useState(false)
  const [quitting, setQuitting] = useState(false)
  const [quitDone, setQuitDone] = useState(false)

  const device = devices.find((item) => String(item.serial_number) === String(serial))
  const vbus = valueOf(telemetry, LIVE.vbus)
  const shortSerial = serial ? `…${String(serial).slice(-6)}` : '未连接'

  const confirmQuit = async () => {
    setQuitting(true)
    try {
      await shutdownBackend()
    } finally {
      setQuitting(false)
      setQuitOpen(false)
      setQuitDone(true)
    }
  }

  return (
    <aside className="sidebar">
      <div className="brand">
        <div className="brand-mark">OD</div>
        <div>
          <div className="brand-name">ODrive 控制台</div>
          <div className="brand-sub">V3.6-56V · 专用调试台</div>
        </div>
      </div>

      <nav className="nav">
        {NAV.map((group) => (
          <div className="nav-group" key={group.group}>
            <div className="nav-group-label">{group.group}</div>
            {group.items.map((item) => {
              const Icon = item.icon
              return (
                <button
                  key={item.id}
                  type="button"
                  className={`nav-item ${page === item.id && serial ? 'is-active' : ''}`.trim()}
                  onClick={() => onNavigate(item.id)}
                >
                  <Icon size={18} />
                  <span>{item.label}</span>
                  {page === item.id && serial && <span className="nav-active-bar" />}
                </button>
              )
            })}
          </div>
        ))}
      </nav>

      <div className="sidebar-foot">
        <div className="device-mini">
          <div className="device-mini-head">
            <span className={`status-dot status-${status}`} />
            <span>{STATUS_LABEL[status] || status}</span>
          </div>
          <div className="device-mini-serial" title={serial || ''}>{shortSerial}</div>
          <div className="device-mini-meta">
            <span>FW {device?.fw_version || '—'}</span>
            <span className={vbus > 0 ? 'mono' : ''}>{vbus > 0 ? `${fmt(vbus, 2)} V` : '—'}</span>
          </div>
        </div>
        <div className="sidebar-actions">
          <Button
            size="sm"
            variant="ghost"
            icon={RefreshCw}
            onClick={reconnect}
            disabled={!serial || bench.armed === 1 || run?.status === 'running'}
            title="重新扫描并连接"
          >
            重连
          </Button>
          <Button size="sm" variant="ghost" icon={LogOut} onClick={() => setQuitOpen(true)} disabled={bench.armed === 1 || run?.status === 'running'}>
            退出
          </Button>
        </div>
        <div className="sidebar-version">
          GUI {backendVersion || '—'} · 固件 {device?.fw_version || '—'}
        </div>
      </div>

      <ConfirmDialog
        open={quitOpen}
        title="退出 ODrive GUI？"
        description="会关闭本地后端服务。ODrive 会保持当前状态（电机仍可能使能）。建议先停止电机并保存配置。"
        confirmLabel="退出程序"
        tone="danger"
        busy={quitting}
        onCancel={() => setQuitOpen(false)}
        onConfirm={confirmQuit}
      >
        <div className="callout callout-warn">
          <Power size={16} />
          <span>退出前请确认轴处于空闲状态，避免电机继续闭环运行。</span>
        </div>
      </ConfirmDialog>

      {quitDone && (
        <div className="quit-overlay">
          <div className="quit-card">
            <Power size={28} />
            <h2>后端已退出</h2>
            <p>可以关闭此页面。再次使用时运行 <code>./GUI/start.sh</code>。</p>
          </div>
        </div>
      )}
    </aside>
  )
}
