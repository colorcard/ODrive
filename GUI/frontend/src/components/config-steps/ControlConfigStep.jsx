import { Button, Card, CardBody, HStack, Heading, Text, VStack, Tooltip } from '@chakra-ui/react'
import { RepeatIcon } from '@chakra-ui/icons'
import ConfigStep from './ConfigStep'
import { calculateGains, torqueConstantToKv } from '../../utils/helpers/unitConversions'
import { resolvePath } from '../../utils/configSchema'
import { expandAxisPath } from '../../utils/odriveRegistry'

const ControlConfigStep = ({ wizard }) => {
  const p = (template) => expandAxisPath(resolvePath(template, wizard.fwLine), wizard.selectedAxis)

  const tcPath = p('axis{n}.motor.config.torque_constant')
  const cprPath = p('axis{n}.encoder.config.cpr')
  const posGainPath = p('axis{n}.controller.config.pos_gain')
  const velGainPath = p('axis{n}.controller.config.vel_gain')
  const velIntPath = p('axis{n}.controller.config.vel_integrator_gain')

  const motorKv = torqueConstantToKv(wizard.valueOf(tcPath))
  const cpr = wizard.valueOf(cprPath)

  const suggested = calculateGains({ motorKv, cpr })
  const canCalc = suggested.velGain > 0

  const applyCalculated = () => {
    wizard.setValueByPath(posGainPath, round(suggested.posGain, 4))
    wizard.setValueByPath(velGainPath, round(suggested.velGain, 6))
    wizard.setValueByPath(velIntPath, round(suggested.velIntegratorGain, 6))
  }

  const gainsHelper = (
    <Card bg="white" variant="outline" borderColor="industrial.200" mb={4}>
      <CardBody>
        <HStack justify="space-between" align="start">
          <VStack align="start" spacing={0}>
            <Heading size="sm" color="steel.700">建议增益</Heading>
            <Text fontSize="xs" color="industrial.500">
              {canCalc
                ? `pos ${fmt(suggested.posGain)} · vel ${fmt(suggested.velGain)} · vel_int ${fmt(suggested.velIntegratorGain)}`
                : '请先设置电机 Kv、电流限制和编码器 CPR。'}
            </Text>
          </VStack>
          <Tooltip label="应用建议的初始增益">
            <Button
              size="sm"
              colorScheme="green"
              leftIcon={<RepeatIcon />}
              onClick={applyCalculated}
              isDisabled={!canCalc}
            >
              使用计算值
            </Button>
          </Tooltip>
        </HStack>
      </CardBody>
    </Card>
  )

  return <ConfigStep stepId="control" wizard={wizard} extraTop={gainsHelper} />
}

const round = (n, d) => {
  const f = 10 ** d
  return Math.round(n * f) / f
}
const fmt = (n) => (Number.isFinite(n) ? n.toPrecision(3) : '—')

export default ControlConfigStep
