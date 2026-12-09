import { useState } from 'react'
import { Activity, OctagonAlert, Square, TriangleAlert, Unplug, Wrench } from 'lucide-react'
import { useDevice } from '../hooks/useDevice'
import { Button, useToast } from './ui'

const STATE_ICONS = {
  armed: Activity,
  calibrating: Wrench,
  fault: TriangleAlert,
  idle: Square,
  unknown: Unplug,
}

export function AxisStateTag({ bench, prefix }) {
  const Icon = STATE_ICONS[bench.stage]
  return (
    <span className="axis-state-tag" data-stage={bench.stage}>
      <Icon size={15} aria-hidden="true" />
      {prefix && <span className="axis-state-prefix">{prefix}</span>}
      <strong>{bench.label}</strong>
    </span>
  )
}

export function StopAxisButton({ className = '' }) {
  const { status, stopAxis } = useDevice()
  const notify = useToast()
  const [stopping, setStopping] = useState(false)
  const handleStop = async () => {
    setStopping(true)
    try {
      await stopAxis()
      notify({ title: '已确认停止输出', message: '轴 0 已空闲、断使能。', tone: 'warn' })
    } catch (err) {
      notify({ title: '停止未确认', message: `${err.message}。必要时使用台架断电装置。`, tone: 'error' })
    } finally {
      setStopping(false)
    }
  }
  return (
    <Button variant="danger" icon={OctagonAlert} className={`axis-stop ${className}`} onClick={handleStop}
      disabled={status !== 'online' || stopping}
      title={status === 'online' ? '经 USB 请求轴 0 断使能' : '连接中断，使用台架断电装置'}>
      {stopping ? '停止已请求…' : '停止轴 0 输出'}
    </Button>
  )
}
