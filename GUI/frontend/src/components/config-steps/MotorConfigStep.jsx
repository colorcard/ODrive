import { useMemo } from 'react'
import {
  Card,
  CardBody,
  Heading,
  SimpleGrid,
  Stat,
  StatLabel,
  StatNumber,
  StatHelpText,
  HStack,
  Text,
  Badge,
} from '@chakra-ui/react'
import ConfigStep from './ConfigStep'
import ParameterInput from '../config-parameter-fields/ParameterInput'
import {
  torqueConstantToKv,
  kvToTorqueConstant,
  torqueConstant as ktFromKv,
  maxTorque,
} from '../../utils/helpers/unitConversions'
import { resolvePath } from '../../utils/configSchema'
import { expandAxisPath } from '../../utils/odriveRegistry'

const MotorConfigStep = ({ wizard }) => {
  const tcPath = expandAxisPath(resolvePath('axis{n}.motor.config.torque_constant', wizard.fwLine), wizard.selectedAxis)
  const currentLimPath = expandAxisPath(resolvePath('axis{n}.motor.config.current_lim', wizard.fwLine), wizard.selectedAxis)

  const torqueConstant = wizard.valueOf(tcPath)
  const currentLim = wizard.valueOf(currentLimPath)
  const kv = useMemo(() => torqueConstantToKv(torqueConstant), [torqueConstant])

  const kt = ktFromKv(kv)
  const tMax = maxTorque(kv, currentLim)

  const kvCard = (
    <Card bg="white" variant="outline" borderColor="industrial.200" mb={4}>
      <CardBody>
        <Heading size="sm" color="steel.700" mb={3}>电机 Kv</Heading>
        <HStack justify="space-between">
          <Text fontSize="sm" color="industrial.700">电机 Kv（RPM/V）</Text>
          <ParameterInput
            value={kv > 0 ? kv : undefined}
            decimals={1}
            step={10}
            unit="RPM/V"
            onChange={(newKv) => wizard.setValueByPath(tcPath, kvToTorqueConstant(newKv))}
          />
        </HStack>
        <Text fontSize="xs" color="industrial.500" mt={1}>
          由此换算转矩常数：Kt = 8.27 / Kv。Kv 可在电机规格书中查到。
        </Text>
      </CardBody>
    </Card>
  )

  const calculatedCard = (
    <Card bg="white" variant="outline" borderColor="green.200" mt={4}>
      <CardBody>
        <Heading size="sm" color="green.700" mb={3}>计算结果</Heading>
        <SimpleGrid columns={{ base: 1, md: 3 }} spacing={4}>
          <Stat>
            <StatLabel color="industrial.500" fontSize="xs">转矩常数（Kt）</StatLabel>
            <StatNumber color="green.700" fontSize="lg">{kt > 0 ? kt.toFixed(4) : '—'}</StatNumber>
            <StatHelpText mb={0}>Nm/A</StatHelpText>
          </Stat>
          <Stat>
            <StatLabel color="industrial.500" fontSize="xs">最大转矩</StatLabel>
            <StatNumber color="green.700" fontSize="lg">{tMax > 0 ? tMax.toFixed(3) : '—'}</StatNumber>
            <StatHelpText mb={0}>Nm（电流限制下）</StatHelpText>
          </Stat>
          <Stat>
            <StatLabel color="industrial.500" fontSize="xs">电机 Kv</StatLabel>
            <StatNumber color="green.700" fontSize="lg">
              {kv > 0 ? Math.round(kv) : '—'} <Badge colorScheme="green">RPM/V</Badge>
            </StatNumber>
          </Stat>
        </SimpleGrid>
      </CardBody>
    </Card>
  )

  return <ConfigStep stepId="motor" wizard={wizard} extraTop={kvCard} extraBottom={calculatedCard} />
}

export default MotorConfigStep
