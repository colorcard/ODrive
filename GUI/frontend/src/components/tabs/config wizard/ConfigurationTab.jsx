import { useState } from 'react'
import {
  Box,
  Button,
  Flex,
  HStack,
  VStack,
  Text,
  Badge,
  Alert,
  AlertIcon,
  Progress,
  Spinner,
  useDisclosure,
  useToast,
} from '@chakra-ui/react'
import { STEPS } from '../../../utils/configSchema'
import { Zap, Cog, Compass, Gamepad2, Cable, CheckCircle2, Trash2, DownloadCloud, ClipboardList, Save } from 'lucide-react'
import { useConfigWizard } from '../../../hooks/useConfigWizard'
import ConfigStep from '../../config-steps/ConfigStep'
import MotorConfigStep from '../../config-steps/MotorConfigStep'
import ControlConfigStep from '../../config-steps/ControlConfigStep'
import ApplyConfigStep from '../../config-steps/ApplyConfigStep'
import EraseConfigModal from '../../modals/EraseConfigModal'

const STEP_ICONS = {
  power: Zap,
  motor: Cog,
  encoder: Compass,
  control: Gamepad2,
  interface: Cable,
  apply: CheckCircle2,
}

const StepIcon = ({ id }) => {
  const Icon = STEP_ICONS[id] || CheckCircle2
  return <Icon size={18} />
}

const ConfigurationTab = () => {
  const wizard = useConfigWizard()
  const toast = useToast()
  const [stepIndex, setStepIndex] = useState(0)
  const [applying, setApplying] = useState(false)
  const { isOpen: isEraseOpen, onOpen: onEraseOpen, onClose: onEraseClose } = useDisclosure()

  const step = STEPS[stepIndex]
  const isApplyStep = step.id === 'apply'

  const handleApplySave = async () => {
    setApplying(true)
    try {
      const { written, failed } = await wizard.applyChanges()
      if (failed.length) {
        toast({ title: `${failed.length} 项写入失败`, description: failed.map((x) => `${x.path}: ${x.error}`).join('; '), status: 'warning' })
      } else if (written === 0) {
        toast({ title: '没有需要应用的更改', status: 'info', duration: 2000 })
      } else {
        toast({ title: `已应用并保存 ${written} 项更改`, status: 'success' })
      }
    } catch (err) {
      toast({ title: '应用失败', description: String(err.message || err), status: 'error' })
    } finally {
      setApplying(false)
    }
  }

  if (!wizard.isConnected) {
    return (
      <Box p={6} bg="industrial.50" h="100%">
        <Alert status="warning" bg="orange.50" borderColor="orange.200" borderRadius="3px">
          <AlertIcon color="orange.500" />
          请先连接 ODrive 设备，再进入配置向导。
        </Alert>
      </Box>
    )
  }

  const renderStep = () => {
    switch (step.id) {
      case 'motor':
        return <MotorConfigStep wizard={wizard} />
      case 'control':
        return <ControlConfigStep wizard={wizard} />
      case 'apply':
        return <ApplyConfigStep wizard={wizard} />
      default:
        return <ConfigStep stepId={step.id} wizard={wizard} />
    }
  }

  return (
    <Flex direction="column" flex="1" minH="0" overflow="hidden" bg="industrial.50">
      {/* Header: step indicators, progress, navigation, action buttons */}
      <Box bg="white" borderBottom="1px solid" borderColor="industrial.200" p={4} boxShadow="0 1px 2px rgba(16,34,49,.04)">
        <VStack spacing={4}>
          {/* Step indicator buttons */}
          <HStack spacing={2} justify="center" w="100%" overflowX="auto">
            {STEPS.map((s, i) => (
              <Button
                key={s.id}
                size="sm"
                variant={i === stepIndex ? 'solid' : 'outline'}
                colorScheme={i === stepIndex ? 'steel' : 'gray'}
                onClick={() => setStepIndex(i)}
                minW="60px"
                h="50px"
                flexDirection="column"
                fontSize="xs"
              >
                <StepIcon id={s.id} />
                <Text fontSize="xs" mt={1}>{s.label}</Text>
              </Button>
            ))}
          </HStack>

          {/* Pull progress */}
          {wizard.loading && (
            <VStack spacing={2} w="100%" maxW="400px">
              <HStack spacing={2}><Spinner size="sm" color="steel.500" /><Text color="steel.600" fontSize="sm">正在从 ODrive 读取配置…</Text></HStack>
              <Progress isIndeterminate colorScheme="steel" size="sm" borderRadius="md" w="100%" />
            </VStack>
          )}

          {/* Progress bars per step */}
          <HStack spacing={2} justify="center" w="100%" maxW="800px">
            {STEPS.map((s, i) => (
              <VStack key={s.id} spacing={1} minW="60px" flex="1">
                <Box w="100%" h="4px" bg="industrial.100" borderRadius="2px" overflow="hidden">
                  <Box w="100%" h="100%" transition="all 0.3s ease"
                    bg={i < stepIndex ? 'green.500' : i === stepIndex ? 'safety.500' : 'industrial.200'} />
                </Box>
                <Text fontSize="2xs" textAlign="center" fontWeight={i === stepIndex ? 'bold' : 'normal'}
                  color={i < stepIndex ? 'green.600' : i === stepIndex ? 'steel.700' : 'industrial.500'}>
                  {s.label}
                </Text>
              </VStack>
            ))}
          </HStack>

          {/* Navigation */}
          <HStack justify="center" align="center" w="100%" spacing={6}>
            <Button onClick={() => setStepIndex((i) => Math.max(0, i - 1))} isDisabled={stepIndex === 0} variant="outline" colorScheme="gray" size="sm" minW="80px">
              上一步
            </Button>
            <Text fontSize="lg" color="industrial.900" fontWeight="bold">第 {stepIndex + 1} 步：{step.label}</Text>
            <Button onClick={() => setStepIndex((i) => Math.min(STEPS.length - 1, i + 1))} isDisabled={stepIndex === STEPS.length - 1} variant="outline" colorScheme="gray" size="sm" minW="80px">
              下一步
            </Button>
          </HStack>

          {/* Action buttons (hidden on the Apply step, which has its own apply button) */}
          {!isApplyStep && (
            <HStack spacing={3} justify="center" flexWrap="wrap">
              <Button colorScheme="red" variant="outline" size="md" onClick={onEraseOpen} isDisabled={!wizard.isConnected} leftIcon={<Trash2 size={16} />}>
                擦除配置
              </Button>
              <Button colorScheme="steel" variant="outline" size="md" onClick={wizard.pullConfig} isDisabled={!wizard.isConnected} isLoading={wizard.loading} loadingText="读取中…" leftIcon={!wizard.loading ? <DownloadCloud size={16} /> : undefined}>
                读取当前配置
              </Button>
              <Button colorScheme="steel" variant="outline" size="md" onClick={() => setStepIndex(STEPS.length - 1)} isDisabled={!wizard.isConnected} leftIcon={<ClipboardList size={16} />}>
                在应用页检查
              </Button>
              <Button colorScheme="steel" size="md" onClick={handleApplySave} isDisabled={!wizard.isConnected || wizard.changes.length === 0} isLoading={applying} loadingText="应用中…" leftIcon={<Save size={16} />}>
                应用并保存
                {wizard.changes.length > 0 && <Badge ml={2} colorScheme="steel">{wizard.changes.length}</Badge>}
              </Button>
            </HStack>
          )}
        </VStack>
      </Box>

      {/* Step content */}
      <Box flex="1" minH="0" overflowY="auto" overflowX="hidden" p={4}>
        {renderStep()}
      </Box>

      <EraseConfigModal isOpen={isEraseOpen} onClose={onEraseClose} />
    </Flex>
  )
}

export default ConfigurationTab