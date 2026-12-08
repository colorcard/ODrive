import {
  Box,
  Flex,
  VStack,
  HStack,
  Text,
  Badge,
  Divider,
} from '@chakra-ui/react'
import { useEffect } from 'react'
import { useSelector } from 'react-redux'

import DeviceList from './components/DeviceList'
import MainTabs from './components/MainTabs'
import { useDeviceTelemetry } from './hooks/useDeviceTelemetry'
import { isStandalone, heartbeat, shutdownApp } from './api/backend'
import './App.css'

// Mounts the single device telemetry WebSocket (status + charts) for the
// connected device. Safe to keep mounted; it no-ops when nothing is connected.
function TelemetryManager() {
  const serial = useSelector((s) => s.device.connectedDevice?.serial_number)
  useDeviceTelemetry(serial)
  return null
}

// Sidebar footer: static device identity (status / serial / firmware).
function DeviceFooter() {
  const { isConnected, connectedDevice } = useSelector((s) => s.device)
  if (!isConnected || !connectedDevice) {
    return (
      <Box>
        <HStack justify="space-between">
          <Text className="industrial-label">设备状态</Text>
          <Badge colorScheme="red" variant="subtle" fontSize="2xs">未连接</Badge>
        </HStack>
        <Text fontSize="xs" color="industrial.500" mt={2}>
          请选择左侧设备并连接。
        </Text>
      </Box>
    )
  }
  return (
    <Box>
      <HStack justify="space-between" mb={2}>
        <Text className="industrial-label">设备状态</Text>
        <Badge colorScheme="green" variant="solid" fontSize="2xs">已连接</Badge>
      </HStack>
      <VStack spacing={1.5} align="stretch">
        <HStack justify="space-between">
          <Text fontSize="xs" color="industrial.500">设备</Text>
          <Text fontSize="xs" color="industrial.900">ODrive</Text>
        </HStack>
        <HStack justify="space-between">
          <Text fontSize="xs" color="industrial.500">序列号</Text>
          <Text fontSize="xs" color="industrial.900" fontFamily="mono">
            {connectedDevice.serial_number}
          </Text>
        </HStack>
        <HStack justify="space-between">
          <Text fontSize="xs" color="industrial.500">固件</Text>
          <Text fontSize="xs" color="steel.700" fontFamily="mono" fontWeight="600">
            {connectedDevice.fw_version}
          </Text>
        </HStack>
      </VStack>
    </Box>
  )
}

// Standalone mode: keep the backend alive while the tab is open, shut it down
// shortly after the tab closes. No-op when served by the Vite dev server.
function HeartbeatManager() {
  useEffect(() => {
    if (!isStandalone()) return undefined
    heartbeat()
    const id = setInterval(heartbeat, 5000)
    const onClose = () => shutdownApp()
    window.addEventListener('pagehide', onClose)
    return () => {
      clearInterval(id)
      window.removeEventListener('pagehide', onClose)
    }
  }, [])
  return null
}

function App() {
  return (
    <Box className="app-shell">
      <TelemetryManager />
      <HeartbeatManager />
      <Flex h="100vh" w="100%">
        {/* Left Sidebar */}
        <Box className="app-sidebar">
          <Box className="app-brand-block">
            <HStack spacing={3}>
              <Box className="app-logo">OD</Box>
              <VStack align="start" spacing={0}>
                <Text className="app-brand">ODrive 工业控制台</Text>
                <Text className="app-brand-sub">MKS V3.6-56V · FOC</Text>
              </VStack>
            </HStack>
          </Box>

          <Box className="app-sidebar-body">
            <DeviceList />
          </Box>

          <Box className="app-sidebar-footer">
            <Divider mb={3} borderColor="industrial.200" />
            <DeviceFooter />
          </Box>
        </Box>

        {/* Main Content Area */}
        <Box className="app-main">
          <MainTabs />
        </Box>
      </Flex>
    </Box>
  )
}

export default App
