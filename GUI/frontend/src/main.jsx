import { StrictMode } from 'react'
import { createRoot } from 'react-dom/client'
import { Provider } from 'react-redux'
import { PersistGate } from 'redux-persist/integration/react'
import { ChakraProvider, extendTheme } from '@chakra-ui/react'
import { store, persistor } from './store'
import './index.css'
import App from './App.jsx'

const fonts = {
  heading: `'IBM Plex Sans', 'PingFang SC', 'Hiragino Sans GB', 'Microsoft YaHei', 'Noto Sans SC', sans-serif`,
  body: `'IBM Plex Sans', 'PingFang SC', 'Hiragino Sans GB', 'Microsoft YaHei', 'Noto Sans SC', sans-serif`,
  mono: `'IBM Plex Mono', 'JetBrains Mono', 'SFMono-Regular', Menlo, Consolas, monospace`,
}

const lightColorModeManager = {
  type: 'localStorage',
  get: () => 'light',
  set: () => {},
}

const theme = extendTheme({
  config: {
    initialColorMode: 'light',
    useSystemColorMode: false,
  },
  fonts,
  colors: {
    industrial: {
      50: '#e9eff6',
      100: '#dfe8f2',
      200: '#c3d1df',
      300: '#8aa3bb',
      400: '#6c88a4',
      500: '#46647f',
      600: '#2f4b62',
      700: '#283f53',
      800: '#1a2e3e',
      900: '#102231',
    },
    steel: {
      50: '#edf4fa',
      100: '#d6e6f3',
      200: '#b0cde4',
      300: '#7faacb',
      400: '#5689b0',
      500: '#376d96',
      600: '#2a5678',
      700: '#20425d',
      800: '#172f44',
      900: '#0e2030',
    },
    safety: {
      50: '#fff8e8',
      100: '#ffedc4',
      200: '#ffd98c',
      300: '#fbbf4d',
      400: '#f59e0b',
      500: '#d97706',
      600: '#b45309',
      700: '#92400e',
    },
    odrive: {
      50: '#edf4fa',
      100: '#d6e6f3',
      200: '#b0cde4',
      300: '#2a5678',
      400: '#376d96',
      500: '#2a5678',
      600: '#20425d',
      700: '#172f44',
      800: '#0e2030',
      900: '#07131d',
    },
    green: {
      50: '#eaf5ef',
      100: '#cfe8da',
      200: '#a7d3ba',
      300: '#74b894',
      400: '#4a9b73',
      500: '#2b7050',
      600: '#215a40',
      700: '#1b4d36',
      800: '#123a28',
      900: '#0b271b',
    },
    red: {
      50: '#fdf0ee',
      100: '#f9d8d3',
      200: '#f2b3aa',
      300: '#e58679',
      400: '#d65c4c',
      500: '#b83a2f',
      600: '#992c23',
      700: '#7a221b',
      800: '#5c1813',
      900: '#3d0f0c',
    },
    orange: {
      50: '#fff7e8',
      100: '#ffe8bf',
      200: '#ffd28a',
      300: '#fbbf4d',
      400: '#f59e0b',
      500: '#d97706',
      600: '#b45309',
      700: '#92400e',
      800: '#6b2f0a',
      900: '#451e06',
    },
    blue: {
      50: '#edf4fa',
      100: '#d6e6f3',
      200: '#b0cde4',
      300: '#7faacb',
      400: '#5689b0',
      500: '#376d96',
      600: '#2a5678',
      700: '#20425d',
      800: '#172f44',
      900: '#0e2030',
    },
  },
  semanticTokens: {
    colors: {
      'chakra-body-bg': { default: 'industrial.50' },
      'chakra-body-text': { default: 'industrial.900' },
      'chakra-border-color': { default: 'industrial.200' },
      'chakra-subtle-bg': { default: 'industrial.100' },
      'chakra-subtle-text': { default: 'industrial.600' },
      'chakra-placeholder-color': { default: 'industrial.400' },
      'chakra-heading-color': { default: 'industrial.900' },
    },
  },
  styles: {
    global: {
      body: {
        bg: 'industrial.50',
        color: 'industrial.900',
      },
      '::selection': {
        bg: 'safety.200',
        color: 'industrial.900',
      },
    },
  },
  radii: {
    md: '3px',
    lg: '5px',
    xl: '6px',
  },
  shadows: {
    card: '0 1px 2px rgba(16, 34, 49, 0.06), 0 8px 22px rgba(16, 34, 49, 0.04)',
  },
  components: {
    Button: {
      baseStyle: {
        fontWeight: 600,
        letterSpacing: '0.01em',
        borderRadius: '3px',
        _focus: { boxShadow: 'none' },
        _focusVisible: {
          outline: '2px solid',
          outlineColor: 'safety.500',
          outlineOffset: '2px',
        },
      },
      defaultProps: { colorScheme: 'steel' },
    },
    Card: {
      baseStyle: {
        container: {
          bg: 'white',
          border: '1px solid',
          borderColor: 'industrial.200',
          boxShadow: 'card',
          borderRadius: '4px',
        },
      },
    },
    Heading: {
      baseStyle: {
        color: 'industrial.900',
        letterSpacing: '-0.01em',
      },
    },
    Badge: {
      baseStyle: {
        borderRadius: '2px',
        textTransform: 'uppercase',
        letterSpacing: '0.04em',
      },
    },
    Input: {
      defaultProps: { focusBorderColor: 'steel.500' },
    },
    Select: {
      defaultProps: { focusBorderColor: 'steel.500' },
    },
    Tooltip: {
      baseStyle: {
        bg: 'industrial.800',
        color: 'white',
        borderRadius: '3px',
        fontSize: 'xs',
      },
    },
  },
})

createRoot(document.getElementById('root')).render(
  <StrictMode>
    <Provider store={store}>
      <PersistGate loading={null} persistor={persistor}>
        <ChakraProvider theme={theme} colorModeManager={lightColorModeManager}>
          <App />
        </ChakraProvider>
      </PersistGate>
    </Provider>
  </StrictMode>,
)
