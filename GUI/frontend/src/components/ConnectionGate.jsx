import { Cable, Cpu, RefreshCw, ShieldCheck, Usb, Zap } from 'lucide-react'
import { useDevice } from '../hooks/useDevice'
import { Button, Card } from './ui'

export default function ConnectionGate() {
  const { devices, discovering, scanError, discover, connect, status } = useDevice()

  return (
    <div className="gate">
      <section className="gate-hero">
        <div className="gate-kicker">
          <Cable size={15} /> 设备连接
        </div>
        <h2>连接 ODrive V3.6-56V</h2>
        <p>
          控制台通过本机后端独占 USB 串口。连接前请确认 12V 电源已上电、USB 是数据线，
          并且 <code>odrivetool</code> 等其他程序已经关闭。
        </p>
        <div className="gate-actions">
          <Button variant="primary" icon={RefreshCw} onClick={() => discover()} disabled={discovering}>
            {discovering ? '扫描中…' : '重新扫描设备'}
          </Button>
          <span className="gate-hint">设备扫描大约需要 1 秒</span>
        </div>
      </section>

      <div className="gate-grid">
        <Card
          title="发现的设备"
          subtitle="同一时间只能有一个程序访问 ODrive。"
          actions={
            devices.length > 0 ? (
              <span className="badge badge-ok">{devices.length} 台</span>
            ) : (
              <span className="badge badge-neutral">0 台</span>
            )
          }
        >
          {scanError && (
            <div className="callout callout-danger">
              <Zap size={16} />
              <span>{scanError}</span>
            </div>
          )}

          {discovering && devices.length === 0 && (
            <div className="scanning">
              <span className="spinner" />
              <div>
                <strong>正在扫描 USB 设备…</strong>
                <p>如果一直找不到，请检查 DC 电源和 USB 数据线。</p>
              </div>
            </div>
          )}

          {!discovering && devices.length === 0 && !scanError && (
            <div className="empty-scan">
              <Usb size={30} />
              <strong>没有发现 ODrive</strong>
              <p>ODrive 的 USB 不供电，只插 USB 不会启动，必须同时接 12V DC 电源。</p>
            </div>
          )}

          <div className="device-list">
            {devices.map((device) => (
              <div className="device-row" key={device.serial_number}>
                <div className="device-icon">
                  <Cpu size={22} />
                </div>
                <div className="device-info">
                  <div className="device-name">ODrive V3.6-56V</div>
                  <div className="device-serial">序列号 {device.serial_number}</div>
                  <div className="device-meta">
                    固件 {device.fw_version} · 串口独占访问
                  </div>
                </div>
                <Button
                  variant="primary"
                  onClick={() => connect(device.serial_number)}
                  disabled={status === 'connecting'}
                >
                  {status === 'connecting' ? '连接中…' : '连接'}
                </Button>
              </div>
            ))}
          </div>
        </Card>

        <Card title="连接前检查" subtitle="按顺序确认，避免上电就报错。">
          <ul className="checklist">
            <li>
              <span className="check-index">1</span>
              <div>
                <strong>DC 电源 12V 已接</strong>
                <p>首次上电建议限流 1–2A。仅插 USB 不会启动。</p>
              </div>
            </li>
            <li>
              <span className="check-index">2</span>
              <div>
                <strong>编码器接在 J4</strong>
                <p>MKS FocEncoder 为 5V / A / B / Z / GND，增量 ABZ，不可带电插拔。</p>
              </div>
            </li>
            <li>
              <span className="check-index">3</span>
              <div>
                <strong>电机空载、轴可自由转动</strong>
                <p>校准会让电机转动。机械支架未固定前不要进闭环。</p>
              </div>
            </li>
            <li>
              <span className="check-index">4</span>
              <div>
                <strong>没有其他程序占用 USB</strong>
                <p>如果 odrivetool 还开着，请先退出，必要时重新插拔 USB。</p>
              </div>
            </li>
          </ul>
          <div className="callout callout-warn">
            <ShieldCheck size={16} />
            <span>本机确认基线：12V 供电、运行电流 1.0A、过压保护 15V。不要直接通 56V。</span>
          </div>
        </Card>
      </div>
    </div>
  )
}
