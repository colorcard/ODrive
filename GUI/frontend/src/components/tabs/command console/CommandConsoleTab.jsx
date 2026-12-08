import { useRef, useState } from 'react'
import { useSelector } from 'react-redux'
import {
  Box,
  VStack,
  HStack,
  Input,
  Button,
  Text,
  Select,
  FormControl,
  FormLabel,
  SimpleGrid,
  Code,
  Tooltip,
  IconButton,
  Badge,
  Alert,
  AlertIcon,
} from '@chakra-ui/react'
import { Send, Copy, Clock, Trash2, CheckCircle, AlertCircle, Terminal, WifiOff } from 'lucide-react'
import * as backend from '../../../api/backend'
import { parseConsoleCommand } from '../../../utils/consoleCommand'
import { COMMAND_LIBRARY, withAxis } from '../../../utils/commandLibrary'

const CommandConsoleTab = () => {
  const { connectedDevice, isConnected } = useSelector((s) => s.device)
  const selectedAxis = useSelector((s) => s.ui.selectedAxis)
  const serial = connectedDevice?.serial_number

  const [input, setInput] = useState('')
  const [categoryIdx, setCategoryIdx] = useState('')
  const [commandIdx, setCommandIdx] = useState('')
  const [history, setHistory] = useState([])
  const [busy, setBusy] = useState(false)
  const scrollRef = useRef(null)

  const category = categoryIdx !== '' ? COMMAND_LIBRARY[Number(categoryIdx)] : null
  const quickCommand = category && commandIdx !== '' ? category.commands[Number(commandIdx)] : null

  const append = (entry) => {
    setHistory((h) => [...h, entry])
    requestAnimationFrame(() => {
      if (scrollRef.current) scrollRef.current.scrollTop = scrollRef.current.scrollHeight
    })
  }

  const insertQuick = () => {
    if (quickCommand) setInput(withAxis(quickCommand.command, selectedAxis))
  }

  const run = async () => {
    const line = input.trim()
    if (!line || !serial) return
    setBusy(true)
    const timestamp = new Date().toLocaleTimeString()
    try {
      const parsed = parseConsoleCommand(line)
      let result
      if (parsed.error) throw new Error(parsed.error)
      if (parsed.type === 'read') {
        const res = await backend.readProperties(serial, [parsed.path])
        result = `${parsed.path} = ${fmt(res[parsed.path])}`
      } else if (parsed.type === 'write') {
        const res = await backend.writeProperties(serial, [{ path: parsed.path, value: parsed.value }])
        if (res[0].status !== 'ok') throw new Error(res[0].error)
        result = `${parsed.path} = ${parsed.value}`
      } else {
        const res = await backend.invokeCommand(serial, parsed.path, parsed.args)
        result = `${parsed.path}(${parsed.args.join(', ')}) → ${fmt(res.result)}`
      }
      append({ command: line, timestamp, success: true, result })
      setInput('')
    } catch (err) {
      append({ command: line, timestamp, success: false, result: String(err.message || err) })
    } finally {
      setBusy(false)
    }
  }

  const copyCommand = (text) => navigator.clipboard?.writeText(text)

  return (
    <Box h="100%" display="flex" flexDirection="column" bg="industrial.50">
      {/* Header */}
      <HStack px={4} py={3} bg="white" borderBottom="1px solid" borderColor="industrial.200" justify="space-between">
        <HStack>
          <Terminal size={18} color="#2d567a" />
          <Text fontWeight="bold" color="industrial.900">命令控制台</Text>
        </HStack>
        <HStack>
          {isConnected ? (
            <Badge colorScheme="green" variant="solid">已连接</Badge>
          ) : (
            <Badge colorScheme="red" variant="solid"><HStack spacing={1}><WifiOff size={12} /><Text>未连接</Text></HStack></Badge>
          )}
          {serial && <Badge colorScheme="gray" fontFamily="mono">{serial}</Badge>}
        </HStack>
      </HStack>

      {!isConnected && (
        <Alert status="warning" fontSize="sm"><AlertIcon />设备未连接。请先连接设备再执行命令。</Alert>
      )}

      {/* Quick Commands */}
      <Box p={4} bg="white" borderBottom="1px solid" borderColor="industrial.200">
        <HStack justify="space-between" mb={3}>
          <Text fontWeight="semibold" color="industrial.900" fontSize="sm">快捷命令</Text>
          <Badge colorScheme="steel" variant="solid" fontSize="xs">轴 {selectedAxis}</Badge>
        </HStack>
        <SimpleGrid columns={{ base: 1, md: 3 }} spacing={3}>
          <FormControl>
            <FormLabel color="industrial.600" fontSize="xs" mb={1}>分类</FormLabel>
            <Select value={categoryIdx} onChange={(e) => { setCategoryIdx(e.target.value); setCommandIdx('') }}
              bg="white" borderColor="industrial.200" size="sm" placeholder="选择分类">
              {COMMAND_LIBRARY.map((c, i) => (
                <option key={c.category} value={i}>{c.category.toUpperCase()}</option>
              ))}
            </Select>
          </FormControl>
          <FormControl>
            <FormLabel color="industrial.600" fontSize="xs" mb={1}>命令</FormLabel>
            <Select value={commandIdx} onChange={(e) => setCommandIdx(e.target.value)}
              bg="white" borderColor="industrial.200" size="sm" placeholder="选择命令" isDisabled={!category}>
              {category?.commands.map((c, i) => (
                <option key={c.label} value={i}>{c.label} — {withAxis(c.command, selectedAxis)}</option>
              ))}
            </Select>
          </FormControl>
          <VStack align="stretch" spacing={1}>
            <Text color="industrial.600" fontSize="xs" mb={1}>操作</Text>
            <Button colorScheme="steel" size="sm" onClick={insertQuick} isDisabled={!quickCommand} leftIcon={<Copy size={14} />}>
              插入
            </Button>
          </VStack>
        </SimpleGrid>
        {quickCommand && (
          <Box mt={3} p={3} bg="industrial.50" borderRadius="3px" border="1px solid" borderColor="industrial.200">
            <Text fontSize="xs" color="industrial.600" mb={2}>{quickCommand.description}</Text>
            <Code fontSize="xs" colorScheme="steel" p={2} borderRadius="2px">{withAxis(quickCommand.command, selectedAxis)}</Code>
          </Box>
        )}
      </Box>

      {/* Command input */}
      <Box p={4} bg="white" borderBottom="1px solid" borderColor="industrial.200">
        <HStack>
          <Input
            fontFamily="mono"
            placeholder={`输入 ODrive 命令（例如 axis${selectedAxis}.requested_state = 1）`}
            value={input}
            onChange={(e) => setInput(e.target.value)}
            onKeyDown={(e) => e.key === 'Enter' && run()}
            isDisabled={busy}
            bg="industrial.50"
            borderColor="industrial.200"
          />
          <Button onClick={run} isLoading={busy} colorScheme="steel" leftIcon={<Send size={16} />} isDisabled={!serial}>发送</Button>
        </HStack>
      </Box>

      {/* History */}
      <Box flex="1" overflow="hidden" display="flex" flexDirection="column" p={4}>
        <HStack justify="space-between" mb={2}>
          <HStack><Clock size={16} color="#567592" /><Text fontSize="sm" color="industrial.600">历史记录（{history.length}）</Text></HStack>
          <Tooltip label="清除历史记录">
            <IconButton aria-label="清除历史记录" size="xs" variant="ghost" icon={<Trash2 size={16} />} onClick={() => setHistory([])} />
          </Tooltip>
        </HStack>
        <Box ref={scrollRef} flex="1" overflowY="auto" bg="#102231" borderRadius="3px" border="1px solid" borderColor="#29445a" p={3}>
          {history.length === 0 ? (
            <Text color="#7e99b3" fontSize="sm">还没有执行命令。</Text>
          ) : (
            <VStack align="stretch" spacing={2}>
              {history.map((e, i) => (
                <Box key={i} bg="#172f44" borderRadius="3px" p={2} border="1px solid" borderColor="#29445a">
                  <HStack justify="space-between">
                    <HStack spacing={2}>
                      {e.success ? <CheckCircle size={14} color="#68d391" /> : <AlertCircle size={14} color="#fc8181" />}
                      <Code fontSize="sm" bg="transparent" color="#fbbf4d">{e.command}</Code>
                    </HStack>
                    <HStack spacing={1}>
                      <Text fontSize="2xs" color="#7e99b3">{e.timestamp}</Text>
                      <Tooltip label="复制命令">
                        <IconButton aria-label="复制" size="2xs" variant="ghost" icon={<Copy size={12} />} onClick={() => copyCommand(e.command)} />
                      </Tooltip>
                    </HStack>
                  </HStack>
                  <Text fontSize="xs" color={e.success ? '#d9e7f4' : '#fc8181'} fontFamily="mono" pl={6} whiteSpace="pre-wrap">{e.result}</Text>
                </Box>
              ))}
            </VStack>
          )}
        </Box>
      </Box>
    </Box>
  )
}

function fmt(value) {
  if (value && typeof value === 'object') return JSON.stringify(value)
  return String(value)
}

export default CommandConsoleTab
