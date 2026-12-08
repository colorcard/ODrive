import { useState, memo } from 'react'
import { useSelector } from 'react-redux'
import {
  Box,
  VStack,
  HStack,
  Text,
  Card,
  CardBody,
  CardHeader,
  Heading,
  Progress,
  Badge,
  SimpleGrid,
  Stat,
  StatLabel,
  StatNumber,
  StatHelpText,
  Alert,
  AlertIcon,
  Divider,
  Tooltip,
  Icon,
  useDisclosure,
} from '@chakra-ui/react'
import { WarningIcon } from '@chakra-ui/icons'
import { Cable, Gauge, Search, SlidersHorizontal, TerminalSquare } from 'lucide-react'
import { getAxisStateName } from '../../../utils/configEnums'
import { getErrorDescription, isErrorCritical, describeErrors } from '../../../utils/odriveErrors'
import { troubleshootingFor } from '../../../utils/troubleshooting'
import ErrorTroubleshootingModal from '../../modals/ErrorTroubleshootingModal'
import MotorControlsCard from '../../MotorControlsCard'
import { LIVE_INITIAL_STATE } from '../../../store/slices/liveSlice'
import '../../../styles/DashboardTab.css'

const TelemetryDisplay = memo(({ label, value, unit, color = 'industrial.900' }) => (
  <Stat textAlign="center">
    <StatLabel color="industrial.600">{label}</StatLabel>
    <StatNumber color={color} fontSize="2xl" className="industrial-value" whiteSpace="nowrap">
      <Box display="inline-block" minWidth="60px" textAlign="right">
        {typeof value === 'number' ? value.toFixed(2) : value}
      </Box>{' '}{unit}
    </StatNumber>
  </Stat>
))
TelemetryDisplay.displayName = 'TelemetryDisplay'

const VoltageProgress = memo(({ voltage }) => (
  <Box w="100%">
    <HStack justify="space-between" mb={2}>
      <Text color="industrial.600">母线电压</Text>
      <Text fontWeight="700" color="industrial.900" className="industrial-value">
        {(voltage ?? 0).toFixed(1)} V
      </Text>
    </HStack>
    <Progress
      value={((voltage ?? 0) / 56) * 100}
      colorScheme={voltage > 50 ? 'red' : voltage > 40 ? 'yellow' : 'green'}
      size="sm"
      borderRadius="2px"
    />
  </Box>
))
VoltageProgress.displayName = 'VoltageProgress'

const TemperatureDisplay = memo(({ temp, label, maxTemp = 100 }) => (
  <Box w="100%">
    <HStack justify="space-between" mb={2}>
      <Text color="industrial.600">{label}</Text>
      <Text
        fontWeight="700"
        color={(temp ?? 0) > 80 ? 'red.600' : 'industrial.900'}
        className="industrial-value"
      >
        {(temp ?? 0).toFixed(1)} °C
      </Text>
    </HStack>
    <Progress
      value={((temp ?? 0) / maxTemp) * 100}
      colorScheme={(temp ?? 0) > 80 ? 'red' : (temp ?? 0) > 60 ? 'yellow' : 'green'}
      size="sm"
      borderRadius="2px"
    />
  </Box>
))
TemperatureDisplay.displayName = 'TemperatureDisplay'

const DashboardTab = ({ isActive = true }) => {
  const { connectedDevice, isConnected, availableDevices = [] } = useSelector((s) => s.device)
  const live = useSelector((s) => (isActive ? s.live : LIVE_INITIAL_STATE))
  const selectedAxis = useSelector((s) => s.ui.selectedAxis)

  const [selectedError, setSelectedError] = useState(null)
  const { isOpen, onOpen, onClose } = useDisclosure()

  const currentErrors = {
    axis_error: live.axis_error,
    motor_error: live.motor_error,
    encoder_error: live.encoder_error,
    controller_error: live.controller_error,
    sensorless_error: live.sensorless_error,
  }
  const hasAnyErrors = Object.values(currentErrors).some((e) => e !== 0)

  const stateColor = (state) => {
    if (state === 8) return 'green'
    if (state === 1) return 'blue'
    if (state >= 2 && state <= 7) return 'yellow'
    return 'red'
  }

  const handleErrorClick = (code, kind) => {
    const decoded = describeErrors(kind, code)[0]
    if (decoded) {
      setSelectedError({ ...decoded, group: kind })
      onOpen()
    }
  }

  const renderErrorCard = (title, code, kind, color = 'red') => {
    if (!code) return null
    const critical = isErrorCritical(code, kind)
    return (
      <Alert status={critical ? 'error' : 'warning'} variant="left-accent" borderRadius="2px">
        <AlertIcon />
        <Box flex="1">
          <HStack justify="space-between" mb={1}>
            <Text fontWeight="700" fontSize="sm">{title}</Text>
            <HStack>
              <Badge
                colorScheme={color}
                fontSize="2xs"
                cursor="pointer"
                _hover={{ opacity: 0.8 }}
                onClick={() => handleErrorClick(code, kind)}
              >
                0x{code.toString(16).toUpperCase()}
              </Badge>
              {critical && (
                <Tooltip label="严重错误，需要立即处理">
                  <Icon as={WarningIcon} color="red.500" boxSize={3} />
                </Tooltip>
              )}
            </HStack>
          </HStack>
          <Text fontSize="xs" mb={1}>{getErrorDescription(code, kind)}</Text>
        </Box>
      </Alert>
    )
  }

  const fw = connectedDevice
    ? `v${connectedDevice.fw_version_major ?? 0}.${connectedDevice.fw_version_minor ?? 0}.${connectedDevice.fw_version_revision ?? 0}`
    : '—'

  if (!isConnected) {
    const features = [
      { icon: Gauge, title: '实时仪表盘', desc: '母线电压、电流、温度、位置和速度。' },
      { icon: SlidersHorizontal, title: '配置向导', desc: '按步骤设置电源、电机、编码器和控制参数。' },
      { icon: Search, title: '参数检查器', desc: '浏览完整参数树，直接读写和绘图。' },
      { icon: TerminalSquare, title: '命令控制台', desc: '执行 odrivetool 风格命令和快捷操作。' },
    ]
    return (
      <Box p={6} h="100%" overflow="auto">
        <VStack align="stretch" spacing={5} maxW="1200px" mx="auto">
          <Box>
            <Heading size="lg" color="industrial.900">仪表盘</Heading>
            <Text color="industrial.600" mt={1}>连接 ODrive 后，这里会显示实时遥测和电机控制。</Text>
          </Box>

          <Card bg="white" borderColor="industrial.200" borderWidth="1px">
            <CardBody>
              <HStack spacing={4} align="start">
                <Box
                  w="46px"
                  h="46px"
                  bg="industrial.900"
                  color="safety.300"
                  display="flex"
                  alignItems="center"
                  justifyContent="center"
                  borderRadius="3px"
                  flexShrink={0}
                >
                  <Cable size={22} />
                </Box>
                <VStack align="start" spacing={1} flex="1">
                  <HStack>
                    <Text fontWeight="700" color="industrial.900">先连接设备</Text>
                    <Badge colorScheme={availableDevices.length ? 'green' : 'orange'} variant="subtle">
                      {availableDevices.length ? `检测到 ${availableDevices.length} 台` : '未检测到设备'}
                    </Badge>
                  </HStack>
                  <Text fontSize="sm" color="industrial.600">
                    1. 接好 12V 电源和 USB 数据线；2. 确认左侧出现设备；3. 点击“连接”。
                  </Text>
                  {availableDevices.length === 0 && (
                    <Text fontSize="xs" color="orange.600">
                      没有设备时，请检查 USB 数据线、12V 电源和驱动。
                    </Text>
                  )}
                </VStack>
              </HStack>
            </CardBody>
          </Card>

          <SimpleGrid columns={{ base: 1, md: 2, xl: 4 }} spacing={4}>
            {features.map((f) => {
              const Icon = f.icon
              return (
                <Card key={f.title} bg="white" borderColor="industrial.200" borderWidth="1px">
                  <CardBody>
                    <HStack spacing={2} mb={2}>
                      <Icon size={18} color="#2d567a" />
                      <Text fontWeight="700" color="industrial.900">{f.title}</Text>
                    </HStack>
                    <Text fontSize="sm" color="industrial.600">{f.desc}</Text>
                  </CardBody>
                </Card>
              )
            })}
          </SimpleGrid>

          <Alert status="warning" bg="safety.50" borderColor="safety.200" borderRadius="3px">
            <AlertIcon color="safety.500" />
            <Text fontSize="sm" color="industrial.700">
              安全提示：X2212 只适合 2–4S（最高约 16.8V），不要通 56V；校准前确认电机固定、轴可自由转动。
            </Text>
          </Alert>
        </VStack>
      </Box>
    )
  }

  return (
    <Box p={4} h="100%" maxW="1500px" mx="auto" overflow="hidden">
      <VStack spacing={4} align="stretch" h="100%">
        <Box flex="1" overflow="auto">
          <VStack spacing={5} align="stretch">
            {/* Device Status */}
            <Card bg="white" borderColor="industrial.200" borderWidth="1px">
              <CardHeader className="industrial-card-header" py={3}>
                <HStack justify="space-between">
                  <Heading size="md" color="industrial.900">设备状态</Heading>
                  <Badge colorScheme={stateColor(live.axis_state)} variant="solid" fontSize="sm" px={3} py={1}>
                    {getAxisStateName(live.axis_state)}
                  </Badge>
                </HStack>
              </CardHeader>
              <CardBody>
                <SimpleGrid columns={{ base: 2, md: 4 }} spacing={4}>
                  <Stat>
                    <StatLabel color="industrial.600">序列号</StatLabel>
                    <StatNumber color="industrial.900" fontSize="md" fontFamily="mono">
                      {connectedDevice?.serial_number || '未知'}
                    </StatNumber>
                    <StatHelpText color="industrial.500">ODrive</StatHelpText>
                  </Stat>
                  <Stat>
                    <StatLabel color="industrial.600">固件</StatLabel>
                    <StatNumber color="industrial.900" fontSize="md">{fw}</StatNumber>
                    <StatHelpText color="industrial.500">轴 {selectedAxis}</StatHelpText>
                  </Stat>
                  <Stat>
                    <StatLabel color="industrial.600">错误状态</StatLabel>
                    <StatNumber color="industrial.900" fontSize="md">
                      <HStack spacing={1}>
                        <Badge colorScheme={currentErrors.axis_error ? 'red' : 'green'} fontSize="2xs">
                          轴：{currentErrors.axis_error ? `0x${currentErrors.axis_error.toString(16).toUpperCase()}` : '正常'}
                        </Badge>
                        <Badge colorScheme={currentErrors.motor_error ? 'orange' : 'green'} fontSize="2xs">
                          电机：{currentErrors.motor_error ? `0x${currentErrors.motor_error.toString(16).toUpperCase()}` : '正常'}
                        </Badge>
                        <Badge colorScheme={currentErrors.encoder_error ? 'yellow' : 'green'} fontSize="2xs">
                          编码器：{currentErrors.encoder_error ? `0x${currentErrors.encoder_error.toString(16).toUpperCase()}` : '正常'}
                        </Badge>
                      </HStack>
                    </StatNumber>
                    <StatHelpText color="industrial.500">
                      <HStack spacing={1} mt={1}>
                        <Badge colorScheme={currentErrors.controller_error ? 'purple' : 'green'} fontSize="2xs">
                          控制器：{currentErrors.controller_error ? `0x${currentErrors.controller_error.toString(16).toUpperCase()}` : '正常'}
                        </Badge>
                        <Badge colorScheme={currentErrors.sensorless_error ? 'blue' : 'green'} fontSize="2xs">
                          无感：{currentErrors.sensorless_error ? `0x${currentErrors.sensorless_error.toString(16).toUpperCase()}` : '正常'}
                        </Badge>
                      </HStack>
                    </StatHelpText>
                  </Stat>
                  <Stat>
                    <StatLabel color="industrial.600">轴状态</StatLabel>
                    <StatNumber color="industrial.900" fontSize="md">{live.axis_state}</StatNumber>
                    <StatHelpText color="industrial.500">{getAxisStateName(live.axis_state)}</StatHelpText>
                  </Stat>
                </SimpleGrid>
              </CardBody>
            </Card>

            {/* Errors */}
            {hasAnyErrors && (
              <Card bg="red.50" borderColor="red.200" borderWidth="1px">
                <CardHeader className="industrial-card-header" py={3} bg="red.50">
                  <HStack>
                    <Icon as={WarningIcon} color="red.600" />
                    <Heading size="md" color="red.700">存在错误</Heading>
                  </HStack>
                </CardHeader>
                <CardBody>
                  <VStack spacing={3} align="stretch">
                    {renderErrorCard('轴错误', currentErrors.axis_error, 'axis', 'red')}
                    {renderErrorCard('电机错误', currentErrors.motor_error, 'motor', 'orange')}
                    {renderErrorCard('编码器错误', currentErrors.encoder_error, 'encoder', 'yellow')}
                    {renderErrorCard('控制器错误', currentErrors.controller_error, 'controller', 'purple')}
                    {renderErrorCard('无感估计错误', currentErrors.sensorless_error, 'sensorless', 'blue')}
                  </VStack>
                </CardBody>
              </Card>
            )}

            {/* Power & Thermal */}
            <SimpleGrid columns={{ base: 1, lg: 3 }} spacing={5}>
              <Card bg="white" borderColor="industrial.200" borderWidth="1px">
                <CardHeader className="industrial-card-header" py={3}>
                  <Heading size="md" color="industrial.900">电源与电压</Heading>
                </CardHeader>
                <CardBody>
                  <VStack spacing={4}>
                    <VoltageProgress voltage={live.vbus_voltage} />
                    <Divider borderColor="industrial.200" />
                    <TelemetryDisplay
                      label="电机电流（实测）"
                      value={live.motor_current}
                      unit="A"
                      color={Math.abs(live.motor_current) > 5 ? 'red.600' : 'steel.700'}
                    />
                  </VStack>
                </CardBody>
              </Card>

              <Card bg="white" borderColor="industrial.200" borderWidth="1px">
                <CardHeader className="industrial-card-header" py={3}>
                  <Heading size="md" color="industrial.900">温度监控</Heading>
                </CardHeader>
                <CardBody>
                  <VStack spacing={4}>
                    <TemperatureDisplay temp={live.motor_temp ?? 0} label="电机温度" />
                    <TemperatureDisplay temp={live.fet_temp ?? 0} label="FET 温度" />
                  </VStack>
                </CardBody>
              </Card>

              <Card bg="white" borderColor="industrial.200" borderWidth="1px">
                <CardHeader className="industrial-card-header" py={3}>
                  <Heading size="md" color="industrial.900">编码器反馈</Heading>
                </CardHeader>
                <CardBody>
                  <SimpleGrid columns={{ base: 1, md: 3 }} spacing={6}>
                    <TelemetryDisplay label="位置（圈）" value={live.encoder_pos} unit="" color="steel.700" />
                    <TelemetryDisplay label="速度（圈/秒）" value={live.encoder_vel} unit="" color="steel.700" />
                    <TelemetryDisplay label="Iq（实测）" value={live.motor_current} unit="A" color="steel.700" />
                  </SimpleGrid>
                </CardBody>
              </Card>
            </SimpleGrid>

            <MotorControlsCard isActive={isActive} />
          </VStack>
        </Box>
      </VStack>

      <ErrorTroubleshootingModal
        isOpen={isOpen}
        onClose={onClose}
        error={selectedError}
        guide={selectedError ? troubleshootingFor(selectedError.group, selectedError.flag) : null}
      />
    </Box>
  )
}

export default DashboardTab
