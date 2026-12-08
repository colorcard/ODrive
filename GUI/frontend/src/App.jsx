import { useState } from 'react'
import { RefreshCw } from 'lucide-react'
import { DeviceProvider, useDevice } from './hooks/useDevice'
import { ToastProvider, Button } from './components/ui'
import Sidebar from './components/Sidebar'
import Topbar from './components/Topbar'
import ConnectionGate from './components/ConnectionGate'
import DashboardPage from './pages/DashboardPage'
import ControlPage from './pages/ControlPage'
import ConfigPage from './pages/ConfigPage'
import ChartsPage from './pages/ChartsPage'
import ConsolePage from './pages/ConsolePage'

function Shell() {
  const [page, setPage] = useState('dashboard')
  const { serial, status, reconnect } = useDevice()
  const showBanner = serial && ['rebooting', 'offline', 'reconnecting'].includes(status)

  const renderPage = () => {
    if (!serial) return <ConnectionGate />
    switch (page) {
      case 'control':
        return <ControlPage onNavigate={setPage} />
      case 'config':
        return <ConfigPage />
      case 'charts':
        return <ChartsPage />
      case 'console':
        return <ConsolePage />
      default:
        return <DashboardPage onNavigate={setPage} />
    }
  }

  return (
    <div className="app-shell">
      <Sidebar page={page} onNavigate={setPage} />
      <div className="main">
        <Topbar page={page} />
        {showBanner && (
          <div className="global-banner">
            <RefreshCw size={15} />
            <span>
              {status === 'rebooting'
                ? '配置已保存，设备正在重启。界面会在约 5 秒后自动重新连接。'
                : status === 'reconnecting'
                  ? 'USB 连接中断，正在自动重连…'
                  : '设备已离线。检查 DC 电源与 USB 数据线后重新连接。'}
            </span>
            <Button size="sm" variant="secondary" icon={RefreshCw} onClick={reconnect}>
              重新连接
            </Button>
          </div>
        )}
        <main className="content">{renderPage()}</main>
      </div>
    </div>
  )
}

export default function App() {
  return (
    <ToastProvider>
      <DeviceProvider>
        <Shell />
      </DeviceProvider>
    </ToastProvider>
  )
}
