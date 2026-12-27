import React from 'react'
import {createRoot} from 'react-dom/client'
import {QueryClient,QueryClientProvider} from '@tanstack/react-query'
import App from './App'
import './index.css'
const queryClient=new QueryClient({defaultOptions:{queries:{refetchOnWindowFocus:false,gcTime:60_000}}})
createRoot(document.getElementById('root')!).render(<React.StrictMode><QueryClientProvider client={queryClient}><App/></QueryClientProvider></React.StrictMode>)
