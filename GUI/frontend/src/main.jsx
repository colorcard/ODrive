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

const theme = extendTheme({
  config: {
    initialColorMode: 'light',
    useSystemColorMode: false,
  },
  fonts,
  colors: {
    industrial: {
      50: '#f4f7fa',
      100: '#e8eef5',
      200: '#cfdae7',
      300: '#a9bdd2',
      400: '#7e99b3',
      500: '#567592',
      600: '#3a5a76',
      700: '#29445a',
      800: '#1b3142',
      900: '#102231',
    },
    steel: {
      50: '#eef4fa',
      100: '#d9e7f4',
      200: '#b7d0e8',
      300: '#8bb2d3',
      400: '#5f8fba',
      500: '#3d6f9c',
      600: '#2d567a',
      700: '#21415e',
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
      50: '#eef4fa',
      100: '#d9e7f4',
      200: '#b7d0e8',
      300: '#2d567a',
      400: '#3d6f9c',
      500: '#2d567a',
      600: '#21415e',
      700: '#172f44',
      800: '#0e2030',
      900: '#07131d',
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
        <ChakraProvider theme={theme}>
          <App />
        </ChakraProvider>
      </PersistGate>
    </Provider>
  </StrictMode>,
)
