import React,{lazy,Suspense} from 'react'
import {createRoot} from 'react-dom/client'
import {QueryClient,QueryClientProvider} from '@tanstack/react-query'
import App from './App'
import './index.css'
import type {Landing} from './lib/customer-model'
const PlatformAdmin=lazy(()=>import('./components/PlatformAdminConsole').then(m=>({default:m.PlatformAdminConsole})))
const Customer=lazy(()=>import('./components/CustomerConsole').then(m=>({default:m.CustomerConsole})))
const params=new URLSearchParams(location.search)
const w=window as Window&{__customerLanding?:Landing}
const landing=w.__customerLanding??{slug:params.get('slug')||'',qr:'',expectsQr:false}
delete w.__customerLanding
const queryClient=new QueryClient({defaultOptions:{queries:{refetchOnWindowFocus:false,gcTime:60000}}})
createRoot(document.getElementById('root')!).render(<React.StrictMode><QueryClientProvider client={queryClient}>{params.get('customer')==='1'?<Suspense fallback={<p role="status" className="p-8">Opening your menu…</p>}><Customer initial={landing}/></Suspense>:params.get('platform')==='admin'?<Suspense fallback={<p role="status" className="p-8">Loading platform console…</p>}><PlatformAdmin/></Suspense>:<App/>}</QueryClientProvider></React.StrictMode>)
