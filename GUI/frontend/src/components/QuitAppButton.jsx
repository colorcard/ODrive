import {
  Button,
  Modal,
  ModalOverlay,
  ModalContent,
  ModalHeader,
  ModalBody,
  ModalFooter,
  Text,
  Alert,
  AlertIcon,
  useDisclosure,
} from '@chakra-ui/react'
import { useState } from 'react'
import { shutdownApp } from '../api/backend'

/**
 * Stops the backend process (works in both dev and standalone). Shows a confirm
 * dialog, then a "process killed — safe to close this page" notice.
 */
const QuitAppButton = () => {
  const { isOpen, onOpen, onClose } = useDisclosure()
  const [stopped, setStopped] = useState(false)

  const quit = async () => {
    await shutdownApp()
    setStopped(true)
  }

  return (
    <>
      <Button size="sm" colorScheme="red" variant="outline" onClick={onOpen}>
        退出程序
      </Button>

      <Modal isOpen={isOpen} onClose={stopped ? undefined : onClose} isCentered closeOnOverlayClick={!stopped}>
        <ModalOverlay />
        <ModalContent bg="white">
          <ModalHeader color="red.600">{stopped ? '程序已停止' : '退出 ODrive 控制台？'}</ModalHeader>
          <ModalBody>
            {stopped ? (
              <Alert status="success" borderRadius="md" bg="green.50">
                <AlertIcon />
                后端进程已停止，可以安全关闭此页面。
              </Alert>
            ) : (
              <Text color="industrial.600">
                这会停止后端服务进程。请先应用未保存的更改。
              </Text>
            )}
          </ModalBody>
          <ModalFooter>
            {stopped ? (
              <Button colorScheme="red" onClick={() => window.close()}>关闭页面</Button>
            ) : (
              <>
                <Button variant="ghost" mr={3} onClick={onClose}>取消</Button>
                <Button colorScheme="red" onClick={quit}>退出程序</Button>
              </>
            )}
          </ModalFooter>
        </ModalContent>
      </Modal>
    </>
  )
}

export default QuitAppButton
