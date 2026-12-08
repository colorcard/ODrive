import { useState, lazy, Suspense } from 'react'
import { useSelector } from 'react-redux'
import {
  Box,
  VStack,
  HStack,
  Tabs,
  TabList,
  TabPanels,
  Tab,
  TabPanel,
  Spacer,
  Spinner,
  Text,
} from '@chakra-ui/react'
import UpdateChecker from './UpdateChecker'
import QuitAppButton from './QuitAppButton'

// Lazy-loaded tab components
const ConfigurationTab = lazy(() => import('./tabs/config wizard/ConfigurationTab'))
const InspectorTab = lazy(() => import('./tabs/inspector/InspectorTab'))
const DashboardTab = lazy(() => import('./tabs/dashboard/DashboardTab'))
const PresetsTab = lazy(() => import('./tabs/presets/PresetsTab'))
const CommandConsoleTab = lazy(() => import('./tabs/command console/CommandConsoleTab'))

// Lightweight loading component
const TabLoadingFallback = () => (
  <Box h="100%" display="flex" alignItems="center" justifyContent="center" bg="industrial.50">
    <VStack spacing={3}>
      <Spinner size="lg" color="steel.500" thickness="3px" speed="0.8s" />
      <Text color="industrial.500" fontSize="sm" fontWeight="medium">
        正在加载…
      </Text>
    </VStack>
  </Box>
)

// Tab configuration
const TAB_CONFIG = [
  {
    id: 'dashboard',
    label: '仪表盘',
    component: DashboardTab,
    requiresConnection: false,
    isActive: true,
  },
  {
    id: 'configuration',
    label: '配置向导',
    component: ConfigurationTab,
    requiresConnection: false,
  },
  {
    id: 'presets',
    label: '预设',
    component: PresetsTab,
    requiresConnection: false,
  },
  {
    id: 'inspector',
    label: '参数检查器',
    component: InspectorTab,
    requiresConnection: false,
  },
  {
    id: 'console',
    label: '命令控制台',
    component: CommandConsoleTab,
    requiresConnection: false,
  },
]

const MainTabs = () => {
  const { isConnected, odriveState } = useSelector((state) => state.device)
  const [activeTab, setActiveTab] = useState(0)

  const renderTabContent = (tabConfig, index) => {
    const Component = tabConfig.component
    const commonProps = { isConnected }

    const getTabProps = () => {
      switch (tabConfig.id) {
        case 'dashboard':
          return { ...commonProps, odriveState, isActive: activeTab === index }
        case 'inspector':
          return { ...commonProps, odriveState, isActive: activeTab === index }
        default:
          return commonProps
      }
    }

    return (
      <TabPanel key={tabConfig.id} p={0} h="100%">
        <Component {...getTabProps()} />
      </TabPanel>
    )
  }

  return (
    <Box flex="1" bg="transparent" overflow="hidden">
      <Tabs
        index={activeTab}
        onChange={setActiveTab}
        variant="line"
        colorScheme="steel"
        h="100%"
        display="flex"
        flexDirection="column"
        overflow="hidden"
        isLazy
        lazyBehavior="keepMounted"
      >
        <TabList
          bg="white"
          borderBottom="1px solid"
          borderColor="industrial.200"
          px={5}
          pt={2}
          gap={1}
          boxShadow="0 1px 2px rgba(16, 34, 49, 0.04)"
        >
          {TAB_CONFIG.map((tabConfig) => (
            <Tab
              key={tabConfig.id}
              color="industrial.600"
              fontWeight={600}
              fontSize="sm"
              px={4}
              py={3}
              borderBottom="3px solid transparent"
              _hover={{ color: 'steel.700', bg: 'industrial.50' }}
              _selected={{
                color: 'steel.700',
                borderBottomColor: 'safety.500',
                fontWeight: 700,
                bg: 'industrial.50',
              }}
              _focus={{ boxShadow: 'none' }}
              _focusVisible={{ outline: '2px solid', outlineColor: 'safety.500', outlineOffset: '2px' }}
            >
              {tabConfig.label}
            </Tab>
          ))}

          <Spacer />
          <HStack spacing={3} pr={2}>
            <UpdateChecker />
            <QuitAppButton />
          </HStack>
        </TabList>

        <Suspense fallback={<TabLoadingFallback />}>
          <TabPanels flex="1" minH="0" bg="transparent">
            {TAB_CONFIG.map((tabConfig, index) => (
              <TabPanel
                key={tabConfig.id}
                p={0}
                height="100%"
                display="flex"
                flexDir="column"
                overflowY="auto"
                overflowX="hidden"
              >
                {renderTabContent(tabConfig, index)}
              </TabPanel>
            ))}
          </TabPanels>
        </Suspense>
      </Tabs>
    </Box>
  )
}

export default MainTabs
