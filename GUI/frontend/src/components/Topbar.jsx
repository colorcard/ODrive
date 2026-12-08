import { useState } from 'react'
import { OctagonAlert, Save } from 'lucide-react'
import { useDevice } from '../hooks/useDevice'
import { Button, ConfirmDialog, useToast } from './ui'
import { LIVE } from '../utils/paths'
import { toNumber, valueOf } from '../utils/format'
import { describeAxisState } from '../utils/errors'

const PAGE_META = {
  dashboard: { title: '总览', subtitle: '设备状态、母线、电流、错误与快速操作' },
  charts: { title: '实时曲线', subtitle: '母线电压、相电流、转速、位置与温度趋势' },
  control: { title: '运动控制', subtitle: '位置 / 速度 / 转矩控制与校准维护' },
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
  const {
    status,
    serial,
    telemetry,
    write,
    saveConfiguration,
    pushLog,
  } = useDevice()
  const notify = useToast()
  const [saveOpen, setSaveOpen] = useState(false)
  const [saving, setSaving] = useState(false)
  const [stopping, setStopping] = useState(false)
  const meta = PAGE_META[page] || PAGE_META.dashboard
  const axisState = toNumber(valueOf(telemetry, LIVE.state))
  const stateInfo = describeAxisState(axisState)
  const axisIdle = axisState === 1

  const handleSave = async () => {
    setSaving(true)
    try {
      await saveConfiguration()
      notify({
        title: '配置已写入 Flash',
        message: '设备正在重启，界面会在约 5 秒后自动重连。',
        tone: 'warn',
      })
      setSaveOpen(false)
    } catch (err) {
      notify({ title: '保存失败', message: err?.message || String(err), tone: 'error' })
    } finally {
      setSaving(false)
    }
  }

  const handleStop = async () => {
    if (!serial) return
    setStopping(true)
    try {
      await write([{ path: 'axis0.requested_state', value: 1 }], '紧急停止')
      pushLog('warn', '已发送紧急停止：轴切到空闲，电机断使能')
      notify({ title: '已停止', message: '轴已切到空闲状态，电机不再输出转矩。', tone: 'warn' })
    } catch (err) {
      notify({ title: '停止失败', message: err?.message || String(err), tone: 'error' })
    } finally {
      setStopping(false)
    }
  }

  return (
    <header className="topbar">
      <div className="topbar-title">
        <h1>{meta.title}</h1>
        <p>{meta.subtitle}</p>
      </div>

      <div className="topbar-actions">
        <div className={`conn-pill conn-${status}`}>
          <span className={`status-dot status-${status}`} />
          <span>{STATUS_LABEL[status] || status}</span>
          {serial && <span className="conn-serial">…{String(serial).slice(-6)}</span>}
        </div>

        <Button
          variant="danger"
          icon={OctagonAlert}
          onClick={handleStop}
          disabled={status !== 'online' || stopping}
          title="立即把轴切到空闲并断使能"
        >
          紧急停止
        </Button>

        <Button
          variant="primary"
          icon={Save}
          onClick={() => setSaveOpen(true)}
          disabled={status !== 'online'}
        >
          保存到 Flash
        </Button>
      </div>

      <ConfirmDialog
        open={saveOpen}
        title="保存配置并重启设备？"
        description="把当前运行参数写入 ODrive Flash。保存后设备会自动重启，USB 连接短暂中断。"
        confirmLabel="保存并重启"
        tone="primary"
        requireCheck={!axisIdle}
        checkLabel="轴不在空闲状态，我仍要保存并重启设备"
        busy={saving}
        onCancel={() => setSaveOpen(false)}
        onConfirm={handleSave}
      >
        {!axisIdle && (
          <div className="callout callout-danger">
            <OctagonAlert size={16} />
            <span>
              当前轴状态为“{stateInfo.label}”。保存会立即重启设备并中断运动，
              请先停止电机再保存。
            </span>
          </div>
        )}
        <div className="callout callout-info">
          <Save size={16} />
          <span>重启后需要重新做编码器偏置校准（当前未启用 Z 相索引）。</span>
        </div>
      </ConfirmDialog>
    </header>
  )
}
