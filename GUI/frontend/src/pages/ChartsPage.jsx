import { useEffect, useMemo, useState } from 'react'
import { Activity, Download, Pause, Play, Radio } from 'lucide-react'
import { useDevice } from '../hooks/useDevice'
import { Badge, Button, Card } from '../components/ui'
import TrendChart from '../components/TrendChart'
import { LIVE } from '../utils/paths'
import { fmt, toNumber, valueOf } from '../utils/format'
import { describeAxisState } from '../utils/errors'

const SERIES = [
  { key: 'vbus', title: '母线电压', unit: 'V', color: '#1f6f9c', digits: 2 },
  { key: 'iq', title: '相电流 Iq', unit: 'A', color: '#d96c0d', digits: 3 },
  { key: 'vel', title: '轴速度', unit: 'turn/s', color: '#177a52', digits: 3 },
  { key: 'pos', title: '轴位置', unit: 'turn', color: '#5b4b8a', digits: 4 },
  { key: 'fet', title: 'FET 温度', unit: '°C', color: '#b3362a', digits: 1, domain: [0, 80] },
  { key: 'ibus', title: '母线电流', unit: 'A', color: '#2a7f8f', digits: 3 },
]

export default function ChartsPage() {
  const { telemetry, history, lastUpdate, status } = useDevice()
  const [paused, setPaused] = useState(false)
  const [frozen, setFrozen] = useState(null)
  const [now, setNow] = useState(Date.now())

  useEffect(() => {
    const timer = setInterval(() => setNow(Date.now()), 1000)
    return () => clearInterval(timer)
  }, [])

  const view = paused && frozen ? frozen : history
  const stateInfo = describeAxisState(toNumber(valueOf(telemetry, LIVE.state)))
  const currentLim = toNumber(valueOf(telemetry, LIVE.currentLim)) ?? 1
  const samples = view.t.length
  const seconds = Math.round(samples * 0.25)
  const age = lastUpdate ? now - lastUpdate : null
  const stale = age !== null && age > 2000

  const domains = useMemo(
    () => ({
      iq: [-(currentLim * 1.2), currentLim * 1.2],
    }),
    [currentLim],
  )

  const togglePause = () => {
    if (paused) {
      setPaused(false)
      setFrozen(null)
    } else {
      setFrozen(history)
      setPaused(true)
    }
  }

  const exportCsv = () => {
    const header = ['time', 'vbus_voltage', 'ibus', 'iq', 'vel', 'pos', 'fet_temp', 'motor_temp']
    const lines = [header.join(',')]
    for (let index = 0; index < view.t.length; index += 1) {
      const row = [
        new Date(view.t[index]).toISOString(),
        view.vbus[index],
        view.ibus[index],
        view.iq[index],
        view.vel[index],
        view.pos[index],
        view.fet[index],
        view.motor[index],
      ]
      lines.push(row.map((value) => (value === null || value === undefined ? '' : value)).join(','))
    }
    const blob = new Blob([lines.join('\n')], { type: 'text/csv;charset=utf-8' })
    const url = URL.createObjectURL(blob)
    const link = document.createElement('a')
    link.href = url
    link.download = `odrive-telemetry-${Date.now()}.csv`
    link.click()
    URL.revokeObjectURL(url)
  }

  return (
    <div className="page-stack">
      <section className="chart-toolbar">
        <div>
          <div className="eyebrow">遥测</div>
          <h2>实时趋势</h2>
          <p>
            单条 WebSocket 以 4 Hz 采样，缓冲 {samples} 点，约 {seconds} 秒。
            {stale && <span className="text-danger"> 数据已超过 2 秒未更新。</span>}
          </p>
        </div>
        <div className="chart-toolbar-actions">
          <Badge tone={status === 'online' && !stale ? 'ok' : 'warn'} dot>
            {status === 'online' ? (stale ? '数据延迟' : '正在采样') : '连接中断'}
          </Badge>
          <Button variant="secondary" icon={paused ? Play : Pause} onClick={togglePause}>
            {paused ? '继续显示' : '暂停显示'}
          </Button>
          <Button variant="secondary" icon={Download} onClick={exportCsv} disabled={samples === 0}>
            导出 CSV
          </Button>
        </div>
      </section>

      <div className="chart-summary">
        <div>
          <span>轴状态</span>
          <strong>{stateInfo.label}</strong>
        </div>
        <div>
          <span>母线电压</span>
          <strong>{fmt(toNumber(valueOf(telemetry, LIVE.vbus)), 2)} V</strong>
        </div>
        <div>
          <span>Iq</span>
          <strong>{fmt(toNumber(valueOf(telemetry, LIVE.iq)), 3)} A</strong>
        </div>
        <div>
          <span>速度</span>
          <strong>{fmt(toNumber(valueOf(telemetry, LIVE.vel)), 3)} turn/s</strong>
        </div>
        <div>
          <span>位置</span>
          <strong>{fmt(toNumber(valueOf(telemetry, LIVE.pos)), 4)} turn</strong>
        </div>
        <div>
          <span>最后更新</span>
          <strong>{lastUpdate ? new Date(lastUpdate).toLocaleTimeString('zh-CN') : '—'}</strong>
        </div>
      </div>

      {samples === 0 && (
        <div className="empty-chart">
          <Radio size={26} />
          <div>
            <strong>正在等待遥测数据</strong>
            <p>连接设备后，曲线会从当前位置开始记录。切换到其他页面不会中断记录。</p>
          </div>
        </div>
      )}

      <div className="chart-grid chart-grid-2">
        {SERIES.map((series) => (
          <Card key={series.key} bodyClassName="chart-card-body">
            <TrendChart
              title={series.title}
              unit={series.unit}
              color={series.color}
              data={view[series.key]}
              digits={series.digits}
              domain={series.key === 'iq' ? domains.iq : series.domain}
              height={190}
              footer={`${samples} 个采样点`}
            />
          </Card>
        ))}
      </div>

      <div className="callout callout-info">
        <Activity size={16} />
        <span>
          曲线缓冲上限 900 点（约 3 分 45 秒）。暂停只冻结显示，后台仍继续采样；恢复后立刻回到最新数据。
        </span>
      </div>
    </div>
  )
}
