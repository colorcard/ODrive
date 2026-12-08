import { useEffect, useState, useCallback, memo } from 'react'
import { useDispatch, useSelector } from 'react-redux'
import {
  Box,
  VStack,
  HStack,
  Text,
  Card,
  CardBody,
  Button,
  Alert,
  AlertIcon,
  Badge,
  Divider,
  Icon,
  Tooltip,
  useDisclosure,
  useToast,
} from '@chakra-ui/react'
import { InfoIcon } from '@chakra-ui/icons'
import { fetchDevices, connectDevice, disconnectDevice } from '../store/slices/deviceSlice'
import { useMotorControl } from '../hooks/useMotorControl'
import { getAxisStateName } from '../utils/configEnums'
import {
  getErrorDescription,
  getErrorColor,
  isErrorCritical,
  describeErrors,
} from '../utils/odriveErrors'
import { troubleshootingFor } from '../utils/troubleshooting'
import ErrorTroubleshootingModal from './modals/ErrorTroubleshootingModal'
import AxisSelector from './AxisSelector'
import '../styles/DeviceList.css'

const StatusBadge = memo(({ connected }) => (
  <Badge colorScheme={connected ? 'green' : 'gray'} variant="solid" fontSize="2xs" px={2} py={1}>
    {connected ? '已连接' : '可连接'}
  </Badge>
))
StatusBadge.displayName = 'StatusBadge'

const DeviceCard = memo(({ device, index, connected, onConnect, onDisconnect }) => (
  <Card
    w="100%"
    className="device-card"
    bg={connected ? 'steel.50' : 'white'}
    borderColor={connected ? 'steel.300' : 'industrial.200'}
    borderWidth="1px"
    variant="outline"
  >
    <CardBody p={3}>
      <HStack justify="space-between" align="start">
        <VStack align="start" spacing={1} flex="1" minW={0}>
          <Text fontWeight="700" color="industrial.900" noOfLines={1}>
            {device.path || `ODrive 设备 ${index + 1}`}
          </Text>
          <Text fontSize="xs" color="industrial.500" fontFamily="mono" noOfLines={1}>
            序列号：{device.serial_number || '未知'}
          </Text>
          <Text fontSize="xs" color="industrial.500">
            固件：{device.fw_version || '?'}
          </Text>
        </VStack>
        <VStack spacing={2}>
          <StatusBadge connected={connected} />
          {connected ? (
            <Button size="xs" colorScheme="red" variant="outline" onClick={onDisconnect}>
              断开
            </Button>
          ) : (
            <Button size="xs" colorScheme="green" onClick={() => onConnect(device)}>
              连接
            </Button>
          )}
        </VStack>
      </HStack>
    </CardBody>
  </Card>
))
DeviceCard.displayName = 'DeviceCard'

const ErrorRow = memo(({ label, code, kind, onClick }) => {
  if (!code) {
    return (
      <HStack justify="space-between">
        <Text fontSize="sm" color="industrial.600">{label}：</Text>
        <Text fontSize="sm" fontWeight="700" color="green.600">无</Text>
      </HStack>
    )
  }
  const colorScheme = getErrorColor(code, kind)
  const critical = isErrorCritical(code, kind)
  return (
    <VStack spacing={1} align="stretch">
      <HStack justify="space-between">
        <Text fontSize="sm" color="industrial.600">{label}：</Text>
        <HStack>
          <Badge
            colorScheme={colorScheme}
            variant="solid"
            fontSize="2xs"
            cursor="pointer"
            _hover={{ opacity: 0.8 }}
            onClick={() => onClick(code, kind)}
          >
            0x{code.toString(16).toUpperCase()}
          </Badge>
          {critical && (
            <Tooltip label="严重错误，需要立即处理">
              <Icon as={InfoIcon} color="red.500" boxSize={3} />
            </Tooltip>
          )}
        </HStack>
      </HStack>
      <Text fontSize="xs" color="industrial.500" textAlign="right" maxW="220px">
        {getErrorDescription(code, kind)}
      </Text>
    </VStack>
  )
})
ErrorRow.displayName = 'ErrorRow'

const DeviceList = () => {
  const dispatch = useDispatch()
  const { availableDevices, connectedDevice, isConnected, isLoading } = useSelector((s) => s.device)
  const live = useSelector((s) => s.live)
  const selectedAxis = useSelector((s) => s.ui.selectedAxis)
  const { clearErrors } = useMotorControl()
  const toast = useToast()

  const { isOpen, onOpen, onClose } = useDisclosure()
  const [selectedError, setSelectedError] = useState(null)

  const handleConnect = useCallback(
    (d) => {
      dispatch(connectDevice(d))
      toast({
        title: '已连接',
        description: `ODrive ${d.serial_number || ''}`.trim(),
        status: 'success',
        duration: 2000,
      })
    },
    [dispatch, toast]
  )
  const handleDisconnect = useCallback(() => {
    dispatch(disconnectDevice())
    toast({ title: '已断开', status: 'info', duration: 2000 })
  }, [dispatch, toast])

  // Scan only while disconnected; once connected the telemetry WebSocket is the
  // heartbeat, so we stop polling /api/devices to avoid the periodic scan lag.
  useEffect(() => {
    dispatch(fetchDevices())
    if (isConnected) return undefined
    const interval = setInterval(() => dispatch(fetchDevices()), 3000)
    return () => clearInterval(interval)
  }, [dispatch, isConnected])

  const errors = {
    axis: live.axis_error,
    motor: live.motor_error,
    encoder: live.encoder_error,
    controller: live.controller_error,
    sensorless: live.sensorless_error,
  }
  const hasAnyErrors = Object.values(errors).some((e) => e !== 0)

  const handleErrorClick = useCallback(
    (code, kind) => {
      const decoded = describeErrors(kind, code)[0]
      if (decoded) {
        setSelectedError({ ...decoded, group: kind })
        onOpen()
      }
    },
    [onOpen]
  )

  const axisColor = (state) => {
    if (state === 8) return 'green'
    if (state === 1) return 'blue'
    if (state >= 2 && state <= 7) return 'yellow'
    return 'red'
  }

  return (
    <Box className="device-list">
      <VStack spacing={4} align="stretch">
        <HStack justify="space-between" align="start">
          <VStack align="start" spacing={1}>
            <Text fontSize="md" fontWeight="700" color="industrial.900">设备连接</Text>
            <Text fontSize="xs" color="industrial.500">USB / CAN · 实时状态</Text>
            {isConnected && <AxisSelector size="xs" />}
          </VStack>
          <Button
            size="sm"
            colorScheme="steel"
            variant="outline"
            onClick={() => dispatch(fetchDevices())}
            isLoading={isLoading}
            loadingText="扫描中"
          >
            扫描
          </Button>
        </HStack>

        <Box>
          {availableDevices.length === 0 ? (
            <Alert status="info" variant="left-accent" bg="steel.50" borderColor="steel.200" borderRadius="3px">
              <AlertIcon color="steel.500" />
              <Text fontSize="sm" color="industrial.700">
                未发现 ODrive 设备。请检查 USB 数据线、12V 电源和驱动。
              </Text>
            </Alert>
          ) : (
            <VStack spacing={2}>
              {availableDevices.map((device, index) => (
                <DeviceCard
                  key={device.serial_number || `device-${index}`}
                  device={device}
                  index={index}
                  connected={isConnected && connectedDevice?.serial_number === device.serial_number}
                  onConnect={handleConnect}
                  onDisconnect={handleDisconnect}
                />
              ))}
            </VStack>
          )}
        </Box>

        {isConnected && (
          <>
            <Divider borderColor="industrial.200" />
            <Box
              p={3}
              bg="white"
              border="1px solid"
              borderColor="industrial.200"
              borderRadius="3px"
            >
              <Text fontSize="sm" fontWeight="700" mb={3} color="industrial.900">
                设备状态
              </Text>
              <VStack spacing={2} align="stretch">
                <HStack justify="space-between">
                  <Text fontSize="sm" color="industrial.600">母线电压</Text>
                  <Text fontSize="sm" fontWeight="700" className="industrial-value">
                    {live.vbus_voltage.toFixed(1)} V
                  </Text>
                </HStack>
                <HStack justify="space-between">
                  <Text fontSize="sm" color="industrial.600">轴 {selectedAxis} 状态</Text>
                  <Badge colorScheme={axisColor(live.axis_state)} variant="solid">
                    {getAxisStateName(live.axis_state)}
                  </Badge>
                </HStack>
                <HStack justify="space-between">
                  <Text fontSize="sm" color="industrial.600">电机电流</Text>
                  <Text fontSize="sm" fontWeight="700" className="industrial-value">
                    {live.motor_current.toFixed(2)} A
                  </Text>
                </HStack>
                <HStack justify="space-between">
                  <Text fontSize="sm" color="industrial.600">编码器位置</Text>
                  <Text fontSize="sm" fontWeight="700" className="industrial-value">
                    {live.encoder_pos.toFixed(2)}
                  </Text>
                </HStack>
              </VStack>

              {hasAnyErrors && (
                <Button size="xs" colorScheme="red" variant="outline" width="100%" mt={3} onClick={clearErrors}>
                  清除全部错误
                </Button>
              )}

              <VStack spacing={2} align="stretch" mt={3}>
                <ErrorRow label="轴错误" code={errors.axis} kind="axis" onClick={handleErrorClick} />
                {errors.motor !== 0 && (
                  <>
                    <Divider borderColor="industrial.200" />
                    <Text fontSize="sm" fontWeight="700" color="orange.600">电机错误</Text>
                    <ErrorRow label="电机" code={errors.motor} kind="motor" onClick={handleErrorClick} />
                  </>
                )}
                {errors.encoder !== 0 && (
                  <>
                    <Divider borderColor="industrial.200" />
                    <Text fontSize="sm" fontWeight="700" color="orange.600">编码器错误</Text>
                    <ErrorRow label="编码器" code={errors.encoder} kind="encoder" onClick={handleErrorClick} />
                  </>
                )}
                {errors.controller !== 0 && (
                  <>
                    <Divider borderColor="industrial.200" />
                    <Text fontSize="sm" fontWeight="700" color="orange.600">控制器错误</Text>
                    <ErrorRow label="控制器" code={errors.controller} kind="controller" onClick={handleErrorClick} />
                  </>
                )}
                {errors.sensorless !== 0 && (
                  <>
                    <Divider borderColor="industrial.200" />
                    <Text fontSize="sm" fontWeight="700" color="orange.600">无感估计错误</Text>
                    <ErrorRow label="无感" code={errors.sensorless} kind="sensorless" onClick={handleErrorClick} />
                  </>
                )}
              </VStack>
            </Box>
          </>
        )}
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

export default DeviceList
