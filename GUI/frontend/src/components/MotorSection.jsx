import { useId } from 'react'
import { ArrowDownLeft, ArrowUpRight, Minus } from 'lucide-react'
import { AxisStateTag } from './AxisControls'
import { Card } from './ui'
import { fmt, toNumber, valueOf } from '../utils/format'
import { LIVE } from '../utils/paths'
import { MODE_LABELS } from '../utils/benchState'

const TEETH = Array.from({ length: 12 }, (_, i) => i * 30)
const TICKS = Array.from({ length: 36 }, (_, i) => i * 10)
const POLES = Array.from({ length: 14 }, (_, i) => i * 360 / 14)

function angle(turns) {
  return Number.isFinite(turns) ? ((turns % 1 + 1) % 1) * 360 : null
}

function radial(radius, degrees) {
  const radians = degrees * Math.PI / 180
  return `${radius * Math.sin(radians)},${-radius * Math.cos(radians)}`
}

const HALF_POLE = 11.55
const MAGNET = [
  `M ${radial(95, -HALF_POLE)} A 95 95 0 0 1 ${radial(95, HALF_POLE)}`,
  `L ${radial(108, HALF_POLE)} A 108 108 0 0 0 ${radial(108, -HALF_POLE)} Z`,
].join(' ')

function Figure({ degrees, reference }) {
  const id = useId().replaceAll(':', '')
  const hatch = `url(#${id}-hatch)`
  const dots = `url(#${id}-dots)`
  const available = degrees !== null
  return (
    <svg className="rotor-drawing" viewBox="0 0 500 320" role="img" aria-labelledby={`${id}-label`}>
      <title id={`${id}-label`}>X2212 电机径向横截面，外转子随编码器角度更新</title>
      <defs>
        <pattern id={`${id}-hatch`} width="5" height="5" patternUnits="userSpaceOnUse" patternTransform="rotate(-31)">
          <path d="M0 0v5" stroke="#222" strokeWidth="1.4" />
        </pattern>
        <pattern id={`${id}-dots`} width="4" height="4" patternUnits="userSpaceOnUse">
          <circle cx="1.2" cy="1.2" r="0.65" fill="#555" />
        </pattern>
      </defs>
      <g transform="translate(249 159)" stroke="#202020" strokeLinejoin="round">
        <circle r="142" fill="none" stroke="#8b8b8b" strokeWidth=".7" strokeDasharray="2 4" />
        <path d="M-150 .5 153 -.5 M.5 -150 -.5 149" fill="none" stroke="#8a8a8a" strokeDasharray="6 4 1 4" strokeWidth=".75" />
        {TICKS.map((tick) => (
          <line key={tick} transform={`rotate(${tick})`} y1={tick % 30 === 0 ? -130 : -134} y2="-139"
            stroke={tick % 30 === 0 ? '#282828' : '#777'} strokeWidth={tick % 90 === 0 ? 1.8 : 0.8} />
        ))}
        <circle r="118" transform="translate(4 5)" fill={dots} stroke="none" />
        <g className="rotor-assembly" transform={`rotate(${degrees ?? 0})`}>
          <circle r="118" fill="#fff" strokeWidth="2.4" />
          <circle r="115" fill={hatch} strokeWidth=".6" />
          <circle r="109" fill="#fff" strokeWidth="1.4" />
          {POLES.map((pole, index) => (
            <path key={pole} d={MAGNET} transform={`rotate(${pole})`} fill={index % 2 ? dots : '#282828'} />
          ))}
          {available && <path d="M-5 -116 L0 -135 L5 -116 Z" fill="#181818" stroke="#fff" strokeWidth="1.1" />}
        </g>
        <circle r="91" fill="#fbfbfb" stroke="#919191" strokeWidth=".7" strokeDasharray="3 3" />
        {TEETH.map((tick, i) => (
          <g key={tick} transform={`rotate(${tick})`}>
            <path d="M-15 -53 -16 -81 -12 -85 13 -85 17 -81 15 -53Z" fill={i % 2 ? hatch : dots} strokeWidth="1.2" />
            <path d="M-7 -52 -8 -79 8 -79 7 -52Z" fill="#fff" strokeWidth=".8" />
          </g>
        ))}
        <circle r="55" fill="white" strokeWidth="1.8" />
        <circle r="51" fill={dots} opacity=".52" stroke="none" />
        {[45, 135, 225, 315].map((bolt) => (
          <g key={bolt} transform={`rotate(${bolt}) translate(0 -38)`}>
            <circle r="4.3" fill="#fff" strokeWidth="1.3" />
            <path d="M-2 0h4 M0 -2v4" strokeWidth=".65" />
          </g>
        ))}
        <circle r="23" fill="#fff" strokeWidth="2" />
        <circle r="17.8" fill="#f0f0f0" strokeWidth=".7" />
        {available && <g transform={`rotate(${degrees})`} strokeWidth="1.8">
          <path d="M0 -18v-42 M-3 -55 0 -61 3 -55" fill="none" />
          <path d="M-.5 -12 -.1 3" strokeWidth="3" strokeLinecap="round" />
        </g>}
        {reference !== null && <g transform={`rotate(${reference})`} fill="#fff">
          <path d="M0 -26v-44 M0 -119v-20" stroke="#303030" strokeDasharray="3 4" strokeWidth="1.2" />
          <path d="M0 -149 4.2 -142 0 -136 -4.2 -142Z" strokeWidth="1.4" />
        </g>}
        <circle r="2.1" fill="#171717" stroke="none" />
      </g>
      <g className="rotor-drawing-notes">
        <path d="M27 79 118 80l54 46 M340 92l46-31 87 1 M66 246l62 1 104-77" fill="none" stroke="#333" strokeWidth="1.05" />
        <circle cx="172" cy="126" r="2.6" fill="#fff" stroke="#222" />
        <circle cx="340" cy="92" r="2.6" fill="#fff" stroke="#222" />
        <circle cx="232" cy="170" r="2.6" fill="#fff" stroke="#222" />
        <text x="27" y="72">定子 12 槽</text>
        <text x="473" y="53" textAnchor="end">外转子 14 极</text>
        <text x="66" y="264">轴心</text>
      </g>
    </svg>
  )
}

export default function MotorSection({ telemetry, bench }) {
  const live = (path) => bench.online ? toNumber(valueOf(telemetry, path)) : null
  const position = live(LIVE.pos)
  const count = live(LIVE.shadowCount)
  const cpr = live(LIVE.cpr)
  const angleSource = bench.encoderReady && Number.isFinite(position) && bench.online ? 'position'
    : Number.isFinite(count) && Number.isFinite(cpr) && cpr > 0 ? 'relative' : null
  const degrees = angle(angleSource === 'position' ? position : angleSource === 'relative' ? count / cpr : null)
  const reference = bench.running && bench.mode === 3 && angleSource === 'position' ? angle(live(LIVE.posSetpoint)) : null
  const velocity = live(LIVE.vel)
  const iq = bench.armed === 1 ? live(LIVE.iq) : null
  const currentLimit = live(LIVE.currentLim)
  const rate = Number.isFinite(iq) && currentLimit > 0 ? Math.min(Math.abs(iq) / currentLimit, 1) : 0
  const direction = velocity === null ? '方向未知' : Math.abs(velocity) < 0.005 ? '静止'
    : velocity > 0 ? '正向' : '反向'
  const Direction = direction === '正向' ? ArrowUpRight : direction === '反向' ? ArrowDownLeft : Minus
  const mode = bench.online ? MODE_LABELS[bench.mode] : null

  return (
    <Card className="rotor-card" bodyClassName="rotor-card-body" title="电机实时剖面"
      subtitle="X2212 · 径向横截面示意"
      actions={<AxisStateTag bench={bench} prefix="M0" />}>
      <figure className="rotor-figure">
        <div className="rotor-board" data-stage={bench.stage}>
          <Figure degrees={degrees} reference={reference} />
          <div className="rotor-caption">
            <span className="rotor-angle">
              <span>{angleSource === 'relative' ? '编码器相对角' : '转子角度'}</span>
              <strong>{fmt(degrees, 1)}{degrees !== null && '°'}</strong>
            </span>
            <span className="rotor-direction"><Direction size={16} aria-hidden="true" />{direction}</span>
          </div>
        </div>
        <figcaption className="rotor-key">
          <span><i /> 实测角度</span>
          {reference !== null && <span><i className="is-reference" /> 轨迹给定 {fmt(reference, 1)}°</span>}
          <span>{!bench.online ? '实时遥测中断'
            : angleSource === 'relative' ? '上电计数零位 · 偏置待校准' : '实时遥测 · 约 4 Hz'}</span>
        </figcaption>
      </figure>
      <dl className="rotor-metrics">
        <div><dt>设备模式</dt><dd>{mode || '—'}</dd></div>
        <div><dt>位置</dt><dd>{fmt(angleSource === 'position' ? position : null, 4)} <small>圈</small></dd></div>
        <div><dt>转速</dt><dd>{fmt(velocity, 3)} <small>圈/秒</small></dd></div>
        <div><dt>Iq / 限流</dt><dd>{fmt(iq, 3)} <small>/ {fmt(currentLimit, 2)} A</small></dd>
          <div className="rotor-current" aria-hidden="true"><span style={{ width: `${rate * 100}%` }} /></div>
        </div>
        <div><dt>母线</dt><dd>{fmt(live(LIVE.vbus), 2)} <small>V</small></dd></div>
      </dl>
    </Card>
  )
}
