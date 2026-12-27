import React,{lazy,Suspense} from 'react'
import {createRoot} from 'react-dom/client'
import {QueryClient,QueryClientProvider} from '@tanstack/react-query'
import App from './App'
import './index.css'
const PlatformAdmin=lazy(()=>import('./components/PlatformAdminConsole').then(m=>({default:m.PlatformAdminConsole})))
const platformMode=new URLSearchParams(location.search).get('platform')==='admin'
const queryClient=new QueryClient({defaultOptions:{queries:{refetchOnWindowFocus:false,gcTime:60_000}}})
createRoot(document.getElementById('root')!).render(<React.StrictMode><QueryClientProvider client={queryClient}>{platformMode?<Suspense fallback={<p role="status" className="p-8">Loading platform console…</p>}><PlatformAdmin/></Suspense>:<App/>}</QueryClientProvider></React.StrictMode>)
