import {
  Modal,
  ModalOverlay,
  ModalContent,
  ModalHeader,
  ModalCloseButton,
  ModalBody,
  ModalFooter,
  Button,
  VStack,
  HStack,
  Text,
  Box,
  Alert,
  AlertIcon,
} from '@chakra-ui/react'

/**
 * Generic confirmation dialog for the Apply action.
 */
const ConfirmationModal = ({
  isOpen,
  onClose,
  onConfirm,
  isLoading,
  title = 'Apply & Save Configuration',
  description = 'This will write the commands below to the ODrive and save them to non-volatile memory. The device will reboot.',
  confirmText = 'Apply & Save',
  commandCount = 0,
  customCommandCount = 0,
  targetAxis = 0,
}) => (
  <Modal isOpen={isOpen} onClose={onClose} isCentered>
    <ModalOverlay />
    <ModalContent bg="white">
      <ModalHeader color="odrive.300">{title}</ModalHeader>
      <ModalCloseButton />
      <ModalBody>
        <VStack align="stretch" spacing={3}>
          <Text color="industrial.600" fontSize="sm">{description}</Text>
          <Box bg="industrial.50" p={3} borderRadius="md">
            <HStack justify="space-between"><Text fontSize="sm" color="industrial.500">Target:</Text>
              <Text fontSize="sm">{targetAxis === 'both' ? 'Both Axes (0 & 1)' : `Axis ${targetAxis}`}</Text></HStack>
            <HStack justify="space-between"><Text fontSize="sm" color="industrial.500">Commands:</Text>
              <Text fontSize="sm">{commandCount}</Text></HStack>
            {customCommandCount > 0 && (
              <HStack justify="space-between"><Text fontSize="sm" color="industrial.500">Custom commands:</Text>
                <Text fontSize="sm">{customCommandCount}</Text></HStack>
            )}
          </Box>
          {targetAxis === 'both' && (
            <Alert status="warning" borderRadius="md" bg="orange.50" fontSize="sm">
              <AlertIcon /> 正在写入双轴。请确认 Axis 0 和 Axis 1 都连接了电机和编码器；向未连接的轴写入可能使其配置异常。
            </Alert>
          )}
        </VStack>
      </ModalBody>
      <ModalFooter>
        <Button variant="ghost" mr={3} onClick={onClose}>取消</Button>
        <Button colorScheme="steel" onClick={onConfirm} isLoading={isLoading} loadingText="处理中…">
          {confirmText}
        </Button>
      </ModalFooter>
    </ModalContent>
  </Modal>
)

export default ConfirmationModal
