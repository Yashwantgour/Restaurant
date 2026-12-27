import {useState,useEffect,useMemo,useRef,lazy,Suspense,type ReactNode} from 'react'
import {useQuery,useQueryClient} from '@tanstack/react-query'
import type {ColumnDef} from '@tanstack/react-table'
import {motion,useReducedMotion} from 'motion/react'
import {Armchair,ArrowRight,CheckCircle2,ChefHat,ClipboardList,DoorOpen,History,LayoutDashboard,LogOut,Menu,Moon,Plus,Minus,RefreshCw,Search,ShoppingBag,Sun,Trash2,Users,Utensils,Wifi,WifiOff,AlertCircle,ExternalLink} from 'lucide-react'
import {Button} from './ui/button'
import {Card} from './ui/card'
import {Input} from './ui/input'
import {Dialog,DialogContent,DialogTitle,DialogDescription} from './ui/dialog'
import {DataTable} from './DataTable'
import {Status} from './Status'
import {SortableDashboard} from './SortableDashboard'
import {Metric} from './Metric'
import {ApiError,get,write,type Session,type Membership,type TenantContext,type Restaurant} from '../lib/api'
import {cn,money,dateLabel} from '../lib/utils'
import {activeStatuses,tableStatuses,catalogItems,matchingOrders,makeLine,makeOrderPayload,subtotal,positiveId,canServe,canComplete,emptyDraft,type CartLine,type OrderDraft,type StaffOrderPayload,type WaiterOrder,type WaiterTable,type WaiterDashboard,type WaiterCategory,type WaiterItem,type DiningSession} from '../lib/waiter-model'

const Chart=lazy(()=>import('./Chart').then(m=>({default:m.Chart})))
const pages=[
 {id:'overview',title:'Service overview',icon:LayoutDashboard,description:'See the current service queue and table activity.'},
 {id:'floor',title:'Dining floor',icon:Armchair,description:'Manage table service and dining sessions.'},
 {id:'compose',title:'New order',icon:Utensils,description:'Build an order with the current menu and modifiers.'},
 {id:'orders',title:'Active orders',icon:ClipboardList,description:'Follow orders from placement to table service.'},
 {id:'ready',title:'Ready for pickup',icon:ChefHat,description:'Pick up ready orders and confirm delivery.'},
 {id:'history',title:'Order register',icon:History,description:'Search all orders returned by the server.'},
] as const
type Page=typeof pages[number]['id']
type Props={session:Session;membership:Membership;tenant:TenantContext;restaurant?:Restaurant;dark:boolean;toggle:()=>void;onSwitch:(id:string)=>void;onSignOut:()=>void}
type Action={title:string;description:string;permission:string;retryable?:boolean;perform:()=>Promise<void>}
type OrderAttempt={payload:StaffOrderPayload;estimate:number;destination:string}
const statusDot:Record<string,string>={AVAILABLE:'bg-emerald-500',OCCUPIED:'bg-amber-500',RESERVED:'bg-sky-500',INACTIVE:'bg-slate-400'}
const message=(e:unknown)=>typeof e==='string'?e:e instanceof Error?e.message:'Request failed. Refresh before retrying.'
const errText=(e:unknown)=>e instanceof ApiError?'HTTP '+e.status+' · '+e.message:message(e)
const uid=()=>crypto.randomUUID?.()??('waiter-'+Date.now()+'-'+Array.from(crypto.getRandomValues(new Uint32Array(4))).map(x=>x.toString(16)).join('-'))
const roleKey=(id:string)=>['restaurant',id,'waiter'] as const
function Section({title,children,extra,className}:{title:string;children:ReactNode;extra?:ReactNode;className?:string}){
 return <Card className={cn('p-4 sm:p-5 min-w-0',className)}><div className="flex flex-wrap justify-between gap-2 items-center mb-4"><h2 className="text-lg tracking-tight font-semibold">{title}</h2>{extra}</div>{children}</Card>
}
function Empty({children}:{children:ReactNode}){return <div className="rounded-xl border border-dashed bg-muted/20 text-sm text-muted-foreground p-8 text-center">{children}</div>}
function ErrorBox({error,retry}:{error:unknown;retry?:()=>void}){return <div role="alert" className="flex flex-wrap gap-3 items-center p-3 border rounded-xl text-sm bg-card"><AlertCircle size={18} className="text-rose-600 shrink-0"/><span className="flex-1 break-words">{errText(error)}</span>{retry&&<Button variant="outline" size="sm" onClick={retry}>Retry</Button>}</div>}
function useWaiterRead<T>(session:Session,id:string,path:string,enabled:boolean,interval:number|false=false){
 return useQuery<T,Error>({queryKey:[...roleKey(id),path],queryFn:({signal})=>get<T>(path,session,id,signal),enabled,retry:(count,e)=>!(e instanceof ApiError&&[401,403].includes(e.status))&&count<1,staleTime:5000,refetchInterval:interval,refetchOnWindowFocus:'always'})
}
function useWaiterLive(session:Session,id:string,enabled:boolean){
 const qc=useQueryClient(),[state,setState]=useState<'connecting'|'live'|'polling'>('polling')
 useEffect(()=>{
  if(!enabled){setState('polling');return}
  let disposed=false,socket:WebSocket|undefined,retryTimer:number|undefined,refreshTimer:number|undefined,heartbeat:number|undefined,delay=1000
  const invalidate=()=>{if(refreshTimer!==undefined)return;refreshTimer=window.setTimeout(()=>{refreshTimer=undefined;if(!disposed)void qc.invalidateQueries({queryKey:roleKey(id)})},350)}
  function connect(){
   if(disposed)return;setState('connecting')
   try{
    const url=new URL('/ws/waiter',location.origin);url.protocol=location.protocol==='https:'?'wss:':'ws:'
    // Existing Drogon browser contract uses its query-token handshake. Never log the URL/token.
    url.searchParams.set('token',session.token);url.searchParams.set('restaurantId',id)
    const ws=new WebSocket(url);socket=ws
    ws.onopen=()=>{if(disposed||socket!==ws){ws.close();return}delay=1000;setState('live');invalidate();heartbeat=window.setInterval(()=>{if(ws.readyState===WebSocket.OPEN)ws.send(JSON.stringify({action:'PING'}))},25000)}
    ws.onmessage=event=>{
     if(disposed||socket!==ws)return
     try{
      const m=JSON.parse(String(event.data));if(m.restaurantId!=null&&String(m.restaurantId)!==id)return
      // Never trust event payloads as dashboard data; reconcile via authorized REST.
      if(m.type==='CONNECTED'||m.type==='SYNC_SNAPSHOT'||m.type==='NEW_ORDER'||(typeof m.type==='string'&&m.type.startsWith('ORDER_')))invalidate()
      if(m.type==='ERROR')ws.close()
     }catch{/* Ignore malformed notifications. */}
    }
    ws.onerror=()=>{if(!disposed&&socket===ws)setState('polling');ws.close()}
    ws.onclose=()=>{if(heartbeat!==undefined)clearInterval(heartbeat);heartbeat=undefined;if(disposed||socket!==ws)return;setState('polling');retryTimer=window.setTimeout(connect,delay);delay=Math.min(delay*2,15000)}
   }catch{setState('polling');retryTimer=window.setTimeout(connect,delay);delay=Math.min(delay*2,15000)}
  }
  connect()
  return()=>{disposed=true;clearTimeout(retryTimer);clearTimeout(refreshTimer);clearInterval(heartbeat);if(socket){socket.onopen=null;socket.onmessage=null;socket.onerror=null;socket.onclose=null;socket.close()}}
 },[session.token,id,enabled,qc])
 return state
}
export function WaiterTableTile({table,children}:{table:WaiterTable;children?:ReactNode}){
 return <div className="rounded-2xl border bg-card overflow-hidden min-w-0"><div className="flex items-start justify-between gap-2 px-4 pt-4"><div className="flex gap-3 items-center min-w-0"><div className="w-11 h-11 rounded-xl grid place-items-center bg-muted shrink-0"><Armchair size={23}/></div><div className="min-w-0"><div className="font-bold text-lg truncate" title={table.tableName}>{table.tableName}</div><div className="text-xs text-muted-foreground flex items-center gap-1"><Users size={13}/>{table.capacity} seats</div></div></div><Status value={table.status}/></div>
 <div className="px-4 py-4"><div className="grid grid-cols-3 gap-1 text-center rounded-lg bg-muted/70 py-3"><div><div className="font-bold text-xl tabular-nums">{table.activeOrderCount}</div><div className="text-[11px] text-muted-foreground">Active</div></div><div><div className="font-bold text-xl tabular-nums">{table.readyOrderCount}</div><div className="text-[11px] text-muted-foreground">Ready</div></div><div><div className="font-bold text-xl tabular-nums">{table.openSessionCount??0}</div><div className="text-[11px] text-muted-foreground">Sessions</div></div></div>{children&&<div className="mt-3 space-y-2">{children}</div>}</div><div className={cn('h-1.5',statusDot[table.status]??'bg-slate-400')}/></div>
}
function OrderSummary({order,children}:{order:WaiterOrder;children?:ReactNode}){
 return <div className="min-w-0 border rounded-xl p-4 bg-card"><div className="flex flex-wrap justify-between gap-2 items-start"><div className="min-w-0"><div className="font-semibold text-base">{order.tableName||'Counter'}</div><div className="text-xs text-muted-foreground break-all mt-1">{order.orderNumber}</div></div><Status value={order.status}/></div><div className="my-3 space-y-1 text-sm">{order.items?.length?order.items.slice(0,4).map((i,k)=><div key={i.orderItemId??k}>{i.quantity} × {i.itemName}{i.variantName?' · '+i.variantName:''}</div>):<p className="text-muted-foreground">Open order to view items.</p>}{(order.items?.length??0)>4&&<div className="text-xs text-muted-foreground">+{(order.items?.length??0)-4} more lines</div>}</div><div className="flex justify-between items-center text-xs text-muted-foreground"><span>{dateLabel(order.createdAt)}</span><strong className="text-foreground text-sm">{money(order.totalAmount,order.currency)}</strong></div>{children&&<div className="mt-3 flex flex-wrap gap-2">{children}</div>}</div>
}
function MenuThumb({item}:{item:WaiterItem}){
 const [failed,setFailed]=useState(false)
 let image:string|undefined
 if(item.imageUrl&&!failed){try{const u=new URL(item.imageUrl,location.origin);if((u.protocol==='https:'||u.origin===location.origin)&&!u.username&&!u.password)image=u.href}catch{}}
 return <div className="rounded-xl bg-accent w-12 h-12 grid place-items-center shrink-0 overflow-hidden">{image?<img src={image} alt="" loading="lazy" referrerPolicy="no-referrer" className="w-full h-full object-cover" onError={()=>setFailed(true)}/>:<Utensils size={22} className="text-primary"/>}</div>
}
function ItemOptions({item,currency,onAdd,onClose}:{item:WaiterItem;currency?:string;onAdd:(line:CartLine)=>void;onClose:()=>void}){
 const [variant,setVariant]=useState(''),[addons,setAddons]=useState<string[]>([]),[qty,setQty]=useState('1'),[notes,setNotes]=useState(''),[error,setError]=useState('')
 let line:CartLine|undefined;try{line=makeLine(item,variant,addons,Number(qty),notes,'preview')}catch{}
 return <form className="space-y-4" onSubmit={e=>{e.preventDefault();try{onAdd(makeLine(item,variant,addons,Number(qty),notes,uid()));onClose()}catch(e){setError(message(e))}}}>
  <DialogTitle className="text-xl font-bold pr-8">{item.name}</DialogTitle><DialogDescription className="text-sm text-muted-foreground">{item.description||'Customize this item before adding it to the order.'}</DialogDescription>
  <p className="font-bold text-lg">{money(item.price,currency)} <span className="text-xs font-normal text-muted-foreground">base price</span></p>
  {(item.variants??[]).some(v=>v.isActive!==false)&&<label className="grid gap-1 text-sm font-medium">Variant<select className="select" value={variant} onChange={e=>setVariant(e.target.value)}><option value="">Standard</option>{item.variants?.filter(v=>v.isActive!==false).map(v=><option key={v.variantId} value={String(v.variantId)}>{v.name} ({money(v.priceDelta,currency)})</option>)}</select></label>}
  {(item.addOns??[]).some(a=>a.isActive!==false)&&<fieldset className="space-y-2"><legend className="text-sm font-semibold mb-1">Add-ons</legend>{item.addOns?.filter(a=>a.isActive!==false).map(a=><label key={a.addonId} className="flex items-center gap-3 p-2 rounded-lg border text-sm"><input type="checkbox" checked={addons.includes(String(a.addonId))} onChange={e=>setAddons(old=>e.target.checked?[...old,String(a.addonId)]:old.filter(id=>id!==String(a.addonId)))}/><span className="flex-1">{a.name}</span><span>{money(a.price,currency)}</span></label>)}</fieldset>}
  <label className="grid gap-1 text-sm font-medium">Quantity<Input type="number" min={1} max={99} step={1} required value={qty} onChange={e=>setQty(e.target.value)}/></label>
  <label className="grid gap-1 text-sm font-medium">Item notes<Input maxLength={500} placeholder="e.g. No onions" value={notes} onChange={e=>setNotes(e.target.value)}/></label>
  {error&&<div role="alert" className="text-sm text-rose-600">{error}</div>}
  <Button type="submit" className="w-full" disabled={!line}><Plus size={17}/> Add to order {line&&' · '+money(line.unitMinor*line.quantity/100,currency)}</Button>
 </form>
}
export function WaiterConsole({session,membership,tenant,restaurant,dark,toggle,onSwitch,onSignOut}:Props){
 const id=String(membership.restaurantId),permissions=tenant.permissions,can=(p:string)=>permissions.includes(p),qc=useQueryClient(),reduce=useReducedMotion()
 const readService=can('orders.read')&&can('tables.read'),readMenu=can('menu.read'),writeOrder=can('orders.create')&&readMenu
 const [page,setPage]=useState<Page>('overview'),[mobile,setMobile]=useState(false),[palette,setPalette]=useState(false),[navSearch,setNavSearch]=useState('')
 const [tableFilter,setTableFilter]=useState(''),[tableSearch,setTableSearch]=useState(''),[orderStatus,setOrderStatus]=useState(''),[orderTable,setOrderTable]=useState('')
 const [menuSearch,setMenuSearch]=useState(''),[category,setCategory]=useState(''),[item,setItem]=useState<WaiterItem>()
 const [draft,setDraft]=useState<OrderDraft>({...emptyDraft}),[cart,setCart]=useState<CartLine[]>([]),[known,setKnown]=useState<DiningSession[]>([]),[closeId,setCloseId]=useState('')
 const [action,setAction]=useState<Action>(),[attempt,setAttempt]=useState<OrderAttempt>(),[details,setDetails]=useState<string>(),[busy,setBusy]=useState(false),[notice,setNotice]=useState(''),[error,setError]=useState(''),[created,setCreated]=useState<WaiterOrder>()
 useEffect(()=>{if(!attempt&&!busy)return;const warn=(e:BeforeUnloadEvent)=>{e.preventDefault();e.returnValue=''};window.addEventListener('beforeunload',warn);return()=>window.removeEventListener('beforeunload',warn)},[attempt,busy])
 const lock=useRef(false),mounted=useRef(true)
 useEffect(()=>{mounted.current=true;return()=>{mounted.current=false}},[])
 const dashboard=useWaiterRead<WaiterDashboard>(session,id,'/waiter/dashboard',readService,15000)
 const menu=useWaiterRead<{categories:WaiterCategory[]}>(session,id,'/menu',readMenu&&(page==='compose'||cart.length>0),30000)
 const history=useWaiterRead<{orders:WaiterOrder[]}>(session,id,'/waiter/orders?active=false',can('orders.read')&&page==='history',15000)
 const detail=useWaiterRead<{order:WaiterOrder}>(session,id,details?'/orders/'+encodeURIComponent(details):'/orders/0',Boolean(details)&&can('orders.read'))
 const live=useWaiterLive(session,id,readService&&!dashboard.isError)
 const tables=dashboard.data?.tables??[],orders=dashboard.data?.activeOrders??[],ready=dashboard.data?.readyOrders??[],served=dashboard.data?.servedOrders??[]
 const safeDashboard=Boolean(dashboard.data&&!dashboard.isError&&String(dashboard.data.restaurantId)===id)
 const guard=readService&&safeDashboard
 const allowedPages=pages.filter(p=>p.id==='compose'?readMenu&&can('orders.create'):p.id==='history'?can('orders.read'):readService)
 const visiblePage=allowedPages.some(p=>p.id===page)?page:allowedPages[0]?.id
 const currency=restaurant?.currency
 function go(p:Page){if(!allowedPages.some(x=>x.id===p))return;setPage(p);setMobile(false);setPalette(false)}
 useEffect(()=>{const handle=(e:KeyboardEvent)=>{if((e.ctrlKey||e.metaKey)&&e.key.toLowerCase()==='k'){e.preventDefault();setNavSearch('');setPalette(v=>!v)}};window.addEventListener('keydown',handle);return()=>window.removeEventListener('keydown',handle)},[])
 const queries=[dashboard,menu,history,detail]
 useEffect(()=>{if(queries.some(q=>q.error instanceof ApiError&&q.error.status===401))onSignOut()},[dashboard.error,menu.error,history.error,detail.error,onSignOut])
 async function refresh(){await qc.invalidateQueries({queryKey:roleKey(id)})}
 function updateDraft<K extends keyof OrderDraft>(k:K,v:OrderDraft[K]){if(!attempt&&!lock.current)setDraft(old=>({...old,[k]:v}))}
 function pickTable(t:WaiterTable){if(!attempt&&!lock.current){setDraft(old=>({...old,tableId:String(t.tableId),sessionId:''}));go('compose')}}
 async function run(a:Action){
  if(lock.current||!can(a.permission)||tenant.role!=='WAITER')return
  if(!guard&&a.title!=='Unlock order draft'){setError('Refresh and verify current workspace data before submitting.');return}
  lock.current=true;setBusy(true);setNotice('');setError('')
  try{await a.perform();if(mounted.current)setAction(undefined)}
  catch(e){if(mounted.current){setError(errText(e));if(!a.retryable)setAction(undefined);if(e instanceof ApiError&&e.status===401)onSignOut()}}
  finally{if(mounted.current){lock.current=false;setBusy(false);void refresh()}}
 }
 function request(a:Action){if(!lock.current&&can(a.permission)){setError('');setAction(a)}}
 function changeTable(t:WaiterTable,status:string){
  if(status===t.status||!guard||!tableStatuses.some(s=>s===status))return
  if((t.openSessionCount??0)>0&&(status==='AVAILABLE'||status==='INACTIVE')){setError('Close the open dining sessions before making this table available or inactive.');return}
  request({title:'Update table status',description:t.tableName+' → '+status+'. This changes its operational status, not table configuration.',permission:'tables.manage',perform:async()=>{await write('/waiter/tables/'+positiveId(t.tableId)+'/status','PATCH',session,id,{status});setNotice(t.tableName+' is now '+status+'.')}})
 }
 function openSession(t:WaiterTable){
  if(!guard||t.status==='INACTIVE'||(t.openSessionCount??0)>0)return
  request({title:'Open dining session',description:'Open a new dining session for '+t.tableName+'. The server will mark the table occupied. If the response is lost, refresh before trying again.',permission:'tables.manage',perform:async()=>{
   const result=await write<{session:DiningSession}>('/tables/'+positiveId(t.tableId)+'/sessions','POST',session,id,{})
   const s=result.session;if(!s||String(s.restaurantId)!==id||String(s.tableId)!==String(t.tableId))throw new Error('Session response could not be verified. Refresh the table before trying again.')
   positiveId(s.sessionId);setKnown(old=>[...old.filter(x=>String(x.sessionId)!==String(s.sessionId)),s]);setNotice('Session #'+s.sessionId+' opened for '+s.tableName+'. Keep the ID to close later.')
  }})
 }
 function closeSession(sessionId:string,label:string){
  let n:number;try{n=positiveId(sessionId)}catch(e){setError(message(e));return}
  request({title:'Close dining session',description:'Close session #'+n+' '+label+'. Confirm the ID belongs to the intended finished visit. This does not settle any bill.',permission:'tables.manage',perform:async()=>{
   const result=await write<{session:DiningSession}>('/sessions/'+n+'/close','POST',session,id,{})
   if(!result.session||String(result.session.sessionId)!==String(n)||String(result.session.restaurantId)!==id)throw new Error('Session result could not be verified. Refresh before trying again.')
   setKnown(old=>old.filter(s=>String(s.sessionId)!==String(n)));setDraft(old=>old.sessionId===String(n)&&!attempt?{...old,sessionId:''}:old);setCloseId('');setNotice('Session #'+n+' closed by the server.')
  }})
 }
 function transition(o:WaiterOrder,complete=false){
  if(!guard||!(complete?canComplete(o,permissions):canServe(o,permissions)))return
  request({title:complete?'Complete order':'Mark order served',description:(complete?'Confirm the paid, served order is finished: ':'Confirm all items were delivered: ')+o.orderNumber+' · '+(o.tableName||'Counter')+'.',permission:'orders.serve',perform:async()=>{
   await write(complete?'/orders/'+positiveId(o.orderId)+'/status':'/waiter/orders/'+positiveId(o.orderId)+'/serve',complete?'PATCH':'POST',session,id,complete?{status:'COMPLETED'}:{})
   setNotice(o.orderNumber+(complete?' completed.':' marked served.'))
  }})
 }
 const catalog=useMemo(()=>catalogItems(menu.data?.categories??[]),[menu.data])
 const visibleItems=catalog.filter(i=>(!category||String(i.categoryId)===category)&&(!menuSearch||(i.name+' '+(i.categoryName??'')+' '+(i.description??'')).toLowerCase().includes(menuSearch.toLowerCase())))
 function addLine(line:CartLine){if(attempt||lock.current)throw new Error('Resolve the pending order first.');if(menu.isError)throw new Error('Refresh the menu before adding an item.');if(cart.length>=50)throw new Error('Maximum 50 order lines.');setCart(old=>[...old,line]);setError('')}
 function review(){
  if(!writeOrder||!guard||menu.isError||!menu.data)return
  try{
   if(draft.tableId&&!tables.some(t=>String(t.tableId)===draft.tableId&&t.status!=='INACTIVE'))throw new Error('The selected table is no longer available.')
   // Revalidate current menu IDs and availability; use current server catalog for the new estimate.
   const checked=cart.map(l=>{const it=catalog.find(i=>String(i.itemId)===String(l.itemId));if(!it)throw new Error(l.name+' is no longer in the menu.');return makeLine(it,l.variantId?String(l.variantId):'',l.addonIds.map(String),l.quantity,l.notes,l.key)})
   setCart(checked)
   const a=attempt??{payload:makeOrderPayload(checked,draft,uid()),estimate:subtotal(checked),destination:tables.find(t=>String(t.tableId)===draft.tableId)?.tableName??'Counter'}
   confirmOrder(a)
  }catch(e){setError(message(e))}
 }
 function confirmOrder(a:OrderAttempt){request({title:'Place order',description:a.destination+' · '+a.payload.items.length+' line(s) · estimated subtotal '+money(a.estimate,currency)+'. The server calculates current prices, taxes and inventory constraints. Confirm once.',permission:'orders.create',retryable:true,perform:async()=>{
   setAttempt(a)
   const response=await write<{order:WaiterOrder}>('/orders','POST',session,id,a.payload)
   if(!response.order?.orderId||!response.order.orderNumber)throw new Error('Order response was incomplete. Retry the same request key after checking the register.')
   setCreated(response.order);setCart([]);setAttempt(undefined);setDraft(old=>({...emptyDraft,tableId:old.tableId,sessionId:old.sessionId}));setNotice('Created '+response.order.orderNumber+' · server total '+money(response.order.totalAmount,response.order.currency));setPage('orders')
  }})}
 function abandon(){if(lock.current)return;request({title:'Unlock order draft',description:'Only continue if you checked the order register and confirmed the previous request did not create an order. Retrying with the same key is safer if uncertain.',permission:'orders.create',perform:async()=>{setAttempt(undefined);setNotice('Draft unlocked. Review the order register before placing a new order.')}})}
 const detailOrder=detail.data?.order
 const current=pages.find(p=>p.id===visiblePage)
 const filteredTables=tables.filter(t=>(!tableFilter||t.status===tableFilter)&&t.tableName.toLowerCase().includes(tableSearch.toLowerCase()))
 const tableRows=(source:WaiterOrder[])=>matchingOrders(source,orderStatus,orderTable)
 const cols:ColumnDef<WaiterOrder,any>[]=[
  {accessorKey:'orderNumber',header:'Order',cell:({row})=><button className="text-left font-semibold text-primary break-all hover:underline" onClick={()=>setDetails(String(row.original.orderId))}>{row.original.orderNumber}</button>},
  {accessorKey:'tableName',header:'Table',cell:({row})=>row.original.tableName||'Counter'},
  {accessorKey:'orderSource',header:'Source'},
  {accessorKey:'status',header:'Status',cell:({row})=><Status value={row.original.status}/>},
  {accessorKey:'paymentStatus',header:'Payment',cell:({row})=><Status value={row.original.paymentStatus}/>},
  {accessorKey:'totalAmount',header:'Total',cell:({row})=>money(row.original.totalAmount,row.original.currency)},
  {accessorKey:'createdAt',header:'Created',cell:({row})=><span className="whitespace-nowrap">{dateLabel(row.original.createdAt)}</span>},
  {id:'actions',header:'Action',enableSorting:false,cell:({row})=><div className="flex gap-1"><Button size="sm" variant="outline" onClick={()=>setDetails(String(row.original.orderId))}>Details</Button>{guard&&canServe(row.original,permissions)&&<Button disabled={busy} size="sm" onClick={()=>transition(row.original)}>Serve</Button>}{guard&&canComplete(row.original,permissions)&&<Button disabled={busy} size="sm" onClick={()=>transition(row.original,true)}>Complete</Button>}</div>}
 ]
 function queue(items:WaiterOrder[],limit?:number){return items.length?<div className="grid gap-3 md:grid-cols-2 2xl:grid-cols-3">{items.slice(0,limit??items.length).map(o=><OrderSummary key={o.orderId} order={o}><Button variant="outline" size="sm" onClick={()=>setDetails(String(o.orderId))}>View order</Button>{guard&&canServe(o,permissions)&&<Button size="sm" disabled={busy} onClick={()=>transition(o)}><CheckCircle2 size={15}/> Mark served</Button>}{guard&&canComplete(o,permissions)&&<Button size="sm" disabled={busy} onClick={()=>transition(o,true)}>Complete</Button>}</OrderSummary>)}</div>:<Empty>No orders in this queue.</Empty>}
 function tableTile(t:WaiterTable){return <WaiterTableTile key={t.tableId} table={t}>
  {writeOrder&&t.status!=='INACTIVE'&&<Button className="w-full" disabled={busy||!guard||!!attempt} onClick={()=>pickTable(t)}><Plus size={16}/> New order</Button>}
  {can('tables.manage')&&<><label className="grid gap-1 text-xs font-medium">Table status<select aria-label={'Status for '+t.tableName} className="select w-full" disabled={busy||!guard} value={t.status} onChange={e=>changeTable(t,e.target.value)}>{tableStatuses.map(s=><option key={s}>{s}</option>)}</select></label>
  <Button className="w-full" variant="outline" size="sm" disabled={busy||!guard||t.status==='INACTIVE'||(t.openSessionCount??0)>0} onClick={()=>openSession(t)}><DoorOpen size={15}/> Open session</Button>
  {known.filter(s=>String(s.tableId)===String(t.tableId)).map(s=><div key={s.sessionId} className="flex flex-wrap gap-2 items-center text-xs"><span className="flex-1">Session #{s.sessionId}</span><Button variant="outline" size="sm" disabled={busy||!guard} onClick={()=>closeSession(String(s.sessionId),'for '+s.tableName)}>Close session</Button></div>)}</>}
  <Button variant="ghost" size="sm" className="w-full" onClick={()=>{setOrderTable(String(t.tableId));setOrderStatus('');go('orders')}}>View table orders <ArrowRight size={14}/></Button>
 </WaiterTableTile>}
 function overview(){
  const counts=activeStatuses.map(s=>({name:s,value:orders.filter(o=>o.status===s).length})).filter(x=>x.value>0)
  return <><div className="grid grid-cols-2 xl:grid-cols-4 gap-3">
   <Metric label="Available tables" value={tables.filter(t=>t.status==='AVAILABLE').length} icon={Armchair} note={'of '+tables.length+' tables'}/>
   <Metric label="Active orders" value={orders.length} icon={ClipboardList} note="Loaded service orders"/>
   <Metric label="Ready for pickup" value={ready.length} icon={ChefHat} note="Awaiting service"/>
   <Metric label="Served" value={served.length} icon={CheckCircle2} note="Loaded served orders"/>
  </div>
  <SortableDashboard storageKey={'restrocloud.waiter.layout.v1.'+id} widgets={{
   status:<Section title="Service pipeline"><div className="grid sm:grid-cols-[1fr_105px] items-center gap-3">{counts.length?<Suspense fallback={<div className="h-[250px] grid place-items-center">Loading chart…</div>}><Chart dark={dark} label="Active order status distribution" option={{color:['#4e9f88','#9eb7a4','#e3a353','#166b4e','#7b9eb8'],tooltip:{trigger:'item'},series:[{type:'pie',radius:['55%','80%'],label:{show:false},data:counts}]}}/></Suspense>:<Empty>No active orders.</Empty>}<div className="space-y-2">{counts.map(c=><div key={c.name} className="text-xs flex justify-between gap-2"><span>{c.name}</span><strong>{c.value}</strong></div>)}</div></div></Section>,
   usage:<Section title="Dining floor"><div className="space-y-3">{tableStatuses.map(s=>{const n=tables.filter(t=>t.status===s).length;return <div key={s}><div className="flex justify-between items-center text-sm mb-1"><span className="flex gap-2 items-center"><span className={cn('w-2.5 h-2.5 rounded-full',statusDot[s])}/>{s}</span><strong>{n}</strong></div><div className="h-2 bg-muted rounded-full overflow-hidden"><div className={cn('h-full rounded-full',statusDot[s])} style={{width:(tables.length?n/tables.length*100:0)+'%'}}/></div></div>})}</div><Button variant="outline" className="mt-4 w-full" onClick={()=>go('floor')}>Open dining floor <ArrowRight size={15}/></Button></Section>,
   activity:<Section title="Ready for pickup">{queue(ready,3)}{ready.length>3&&<Button variant="outline" className="mt-3 w-full" onClick={()=>go('ready')}>All ready orders</Button>}</Section>,
   actions:<Section title="Quick service"><div className="grid gap-3">{([{id:'compose',title:'Create an order',icon:Utensils},{id:'floor',title:'Manage dining tables',icon:Armchair},{id:'orders',title:'View active orders',icon:ClipboardList},{id:'history',title:'Open order register',icon:History}] as const).filter(p=>allowedPages.some(a=>a.id===p.id)).map(p=><Button key={p.id} className="justify-start h-12" variant="outline" onClick={()=>go(p.id)}><p.icon size={19}/>{p.title}<ArrowRight size={16} className="ml-auto"/></Button>)}</div></Section>
  }}/></>
 }
 function floor(){return <><div className="flex flex-wrap gap-2"><Input className="max-w-xs" placeholder="Search tables…" aria-label="Search tables" value={tableSearch} onChange={e=>setTableSearch(e.target.value)}/><select aria-label="Filter table status" className="select" value={tableFilter} onChange={e=>setTableFilter(e.target.value)}><option value="">All table statuses</option>{tableStatuses.map(s=><option key={s}>{s}</option>)}</select></div><div className="grid gap-3 sm:grid-cols-2 xl:grid-cols-3 2xl:grid-cols-4">{filteredTables.map(tableTile)}</div>{!filteredTables.length&&<Empty>No matching tables.</Empty>}
 {can('tables.manage')&&<Section title="Close a known dining session"><p className="text-sm text-muted-foreground mb-3">The current API returns open session counts, not a session list. Use a confirmed session ID from an earlier open response. Do not guess an ID.</p><div className="flex flex-wrap gap-2"><Input aria-label="Known session ID" inputMode="numeric" value={closeId} onChange={e=>setCloseId(e.target.value)} placeholder="Session ID" className="max-w-[220px]"/><Button variant="outline" disabled={busy||!guard||!/^\d+$/.test(closeId)} onClick={()=>closeSession(closeId,'')}>Review close session</Button></div></Section>}</>}
 function composer(){const locked=!!attempt||busy
  return <div className="grid xl:grid-cols-[minmax(0,1fr)_minmax(310px,370px)] gap-4 items-start"><div className="min-w-0 space-y-4"><Section title="Menu catalog" extra={<span className="text-xs text-muted-foreground">{visibleItems.length} items</span>}><div className="flex gap-2 flex-wrap"><div className="relative flex-1 min-w-[160px]"><Search size={16} className="absolute top-3 left-3 text-muted-foreground"/><Input className="pl-9" aria-label="Search menu" placeholder="Search dishes…" value={menuSearch} onChange={e=>setMenuSearch(e.target.value)}/></div><select className="select" aria-label="Menu category" value={category} onChange={e=>setCategory(e.target.value)}><option value="">All categories</option>{menu.data?.categories?.filter(c=>c.isActive!==false).map(c=><option key={c.categoryId} value={String(c.categoryId)}>{c.name}</option>)}</select></div>
  {menu.isPending?<p className="py-8 text-muted-foreground">Loading menu…</p>:menu.isError?<div className="mt-3"><ErrorBox error={menu.error} retry={()=>void menu.refetch()}/></div>:<div className="grid sm:grid-cols-2 2xl:grid-cols-3 gap-3 mt-4">{visibleItems.map(i=><div key={i.itemId} className="rounded-xl border bg-card p-3 flex flex-col gap-3 min-w-0"><div className="flex gap-3 items-start"><MenuThumb item={i}/><div className="min-w-0"><div className="font-bold break-words">{i.name}</div><div className="text-xs text-muted-foreground">{i.categoryName} · {i.dietaryLabel||'—'}</div></div></div><p className="text-xs text-muted-foreground flex-1 break-words min-h-[1rem]">{i.description}</p><div className="flex flex-wrap justify-between items-center gap-2"><strong>{money(i.price,currency)}</strong><Status value={i.availabilityStatus}/></div><Button variant="outline" disabled={locked||i.availabilityStatus!=='AVAILABLE'||cart.length>=50} onClick={()=>setItem(i)}><Plus size={15}/> Add {i.name}</Button></div>)}</div>}
  {!menu.isPending&&!menu.isError&&!visibleItems.length&&<div className="mt-4"><Empty>No matching dishes.</Empty></div>}</Section></div>
  <Card className="p-4 sm:p-5 xl:sticky xl:top-24 min-w-0"><h2 className="font-bold text-xl flex items-center gap-2"><ShoppingBag size={21}/> Order basket</h2>
  {attempt&&<div className="mt-3 p-3 border border-amber-500 rounded-lg text-sm bg-amber-50 text-amber-900 dark:bg-amber-950 dark:text-amber-100"><strong>Unresolved order request.</strong><p className="my-2">Check the order register. Retry the identical payload with its original request key to avoid duplicates.</p><div className="flex flex-wrap gap-2"><Button size="sm" disabled={busy} onClick={()=>confirmOrder(attempt)}>Retry same order</Button><Button size="sm" variant="outline" disabled={busy} onClick={abandon}>Unlock after checking</Button></div></div>}
  <div className="space-y-3 mt-4"><label className="grid gap-1 text-sm font-medium">Order table<select className="select w-full" disabled={locked} value={draft.tableId} onChange={e=>{setDraft(old=>({...old,tableId:e.target.value,sessionId:''}))}}><option value="">Counter / no table</option>{tables.filter(t=>t.status!=='INACTIVE').map(t=><option key={t.tableId} value={String(t.tableId)}>{t.tableName} · {t.status}</option>)}</select></label>
  {draft.tableId&&<label className="grid gap-1 text-sm font-medium">Dining session (optional)<Input disabled={locked} inputMode="numeric" value={draft.sessionId} onChange={e=>updateDraft('sessionId',e.target.value)} placeholder="Known session ID"/>{known.filter(s=>String(s.tableId)===draft.tableId).map(s=><Button key={s.sessionId} size="sm" variant="outline" disabled={locked} onClick={()=>updateDraft('sessionId',String(s.sessionId))}>Use session #{s.sessionId}</Button>)}</label>}</div>
  <div className="space-y-3 my-4">{cart.length?cart.map(l=><div key={l.key} className="border rounded-xl p-3 space-y-2"><div className="flex justify-between items-start gap-2"><div className="min-w-0"><div className="font-semibold text-sm break-words">{l.name}</div><div className="text-xs text-muted-foreground break-words">{[l.variantName,...l.addonNames].filter(Boolean).join(' · ')}</div>{l.notes&&<div className="text-xs italic break-words">{l.notes}</div>}</div><Button size="icon" variant="ghost" aria-label={'Remove '+l.name} disabled={locked} onClick={()=>setCart(old=>old.filter(x=>x.key!==l.key))}><Trash2 size={16}/></Button></div><div className="flex items-center gap-2 flex-wrap"><Button variant="outline" size="icon" aria-label={'Decrease '+l.name} disabled={locked||l.quantity<=1} onClick={()=>setCart(old=>old.map(x=>x.key===l.key?{...x,quantity:x.quantity-1}:x))}><Minus size={15}/></Button><span className="tabular-nums">{l.quantity}</span><Button variant="outline" size="icon" aria-label={'Increase '+l.name} disabled={locked||l.quantity>=99} onClick={()=>setCart(old=>old.map(x=>x.key===l.key?{...x,quantity:x.quantity+1}:x))}><Plus size={15}/></Button><strong className="ml-auto">{money(l.unitMinor*l.quantity/100,currency)}</strong></div></div>):<Empty>Add a dish to start an order.</Empty>}</div>
  <details className="border rounded-xl p-3"><summary className="cursor-pointer font-medium text-sm">Customer details (optional)</summary><div className="grid gap-2 mt-3">{([{key:'customerName',label:'Customer name',type:'text'},{key:'customerPhone',label:'Customer phone',type:'tel'},{key:'customerEmail',label:'Customer email',type:'email'}] as const).map(f=><label key={f.key} className="grid gap-1 text-xs font-medium">{f.label}<Input type={f.type} maxLength={150} value={draft[f.key]} disabled={locked} onChange={e=>updateDraft(f.key,e.target.value)}/></label>)}</div></details>
  <label className="grid gap-1 text-sm font-medium mt-3">Order notes<Input maxLength={500} disabled={locked} value={draft.notes} onChange={e=>updateDraft('notes',e.target.value)} placeholder="Special instructions"/></label>
  <div className="border-t pt-4 mt-4"><div className="flex justify-between gap-3 items-center"><span className="text-sm">Estimated subtotal</span><strong className="text-xl">{money(subtotal(cart),currency)}</strong></div><p className="text-xs text-muted-foreground my-2">Final amount and tax are calculated by the server.</p><Button className="w-full h-12" disabled={locked||!cart.length||!guard||!writeOrder||menu.isError||!menu.data} onClick={review}>Review and place order <ArrowRight size={16}/></Button></div></Card></div>
 }
 function orderRegister(all:boolean){
  const source=all?history.data?.orders??[]:orders
  return <Section title={all?'All loaded orders':'Active service orders'}><div className="flex flex-wrap gap-2 mb-3"><select className="select" aria-label="Filter order status" value={orderStatus} onChange={e=>setOrderStatus(e.target.value)}><option value="">All statuses</option>{[...activeStatuses,...(all?['COMPLETED','CANCELLED']:[])].map(s=><option key={s}>{s}</option>)}</select><select className="select" aria-label="Filter order table" value={orderTable} onChange={e=>setOrderTable(e.target.value)}><option value="">All tables</option><option value="counter">Counter</option>{tables.map(t=><option key={t.tableId} value={String(t.tableId)}>{t.tableName}</option>)}</select></div>{all&&history.isPending?<p>Loading order register…</p>:all&&history.isError?<ErrorBox error={history.error} retry={()=>void history.refetch()}/>:<DataTable data={tableRows(source)} columns={cols} label={all?'Order register':'Active orders'}/>}</Section>
 }
 function navigation(){return <><div className="flex gap-3 items-center mb-8"><span className="rounded-xl bg-emerald-100 text-emerald-900 w-10 h-10 grid place-items-center font-extrabold">RC</span><div><div className="font-bold tracking-tight text-white">RestroCloud</div><div className="text-xs opacity-70">Waiter console</div></div></div><div className="border-y border-white/10 py-4 mb-5"><div className="font-semibold truncate">{restaurant?.restaurantName??membership.restaurantName??'Restaurant '+id}</div><p className="text-xs opacity-75 mt-1 break-words">{session.user?.name??session.user?.email??'Waiter'} · WAITER</p></div><nav aria-label="Waiter navigation" className="space-y-1">{allowedPages.map(p=><button key={p.id} className={cn('sidebar-link',p.id===visiblePage&&'active')} aria-current={p.id===visiblePage?'page':undefined} onClick={()=>go(p.id)}><p.icon size={19}/>{p.title}{p.id==='ready'&&ready.length>0&&<span className="ml-auto text-xs bg-emerald-100 text-emerald-900 px-2 py-0.5 rounded-full">{ready.length}</span>}{p.id==='compose'&&cart.length>0&&<span className="ml-auto text-xs">{cart.length}</span>}</button>)}</nav><div className="mt-8 border-t border-white/10 pt-4 space-y-2"><a className="sidebar-link" href="/waiter/"><ExternalLink size={17}/> Legacy waiter console</a><button className="sidebar-link" disabled={busy||!!attempt} onClick={onSignOut}><LogOut size={19}/> Sign out</button></div></>}
 return <div className="min-h-dvh lg:flex"><aside className="sidebar hidden lg:block w-[248px] shrink-0 sticky top-0 h-dvh overflow-y-auto p-5">{navigation()}</aside>
  <Dialog open={mobile} onOpenChange={setMobile}><DialogContent className="sidebar max-w-xs left-0 top-0 translate-x-0 translate-y-0 h-dvh max-h-dvh rounded-none p-5 border-none"><DialogTitle className="sr-only">Waiter navigation</DialogTitle><DialogDescription className="sr-only">Choose a service page</DialogDescription>{navigation()}</DialogContent></Dialog>
  <div className="flex-1 min-w-0"><header className="sticky z-20 top-0 bg-card border-b px-3 sm:px-6 py-3 flex flex-wrap items-center gap-2"><Button size="icon" variant="ghost" className="lg:hidden" aria-label="Open waiter navigation" onClick={()=>setMobile(true)}><Menu size={20}/></Button><span className="font-semibold text-sm hidden sm:inline">Restaurant service</span><div className="ml-auto flex gap-1 sm:gap-2 items-center flex-wrap"><span className="inline-flex gap-1 items-center text-xs px-2 py-1 rounded-full bg-muted" role="status">{live==='live'?<Wifi className="text-emerald-600" size={14}/>:<WifiOff size={14}/>} {live==='live'?'Live':live==='connecting'?'Connecting':'Polling'}</span><Button size="icon" variant="outline" aria-label="Search waiter pages" onClick={()=>{setNavSearch('');setPalette(true)}}><Search size={18}/></Button><Button size="icon" variant="ghost" aria-label={dark?'Switch to light theme':'Switch to dark theme'} onClick={toggle}>{dark?<Sun size={18}/>:<Moon size={18}/>}</Button><Button size="icon" variant="ghost" aria-label="Refresh service data" onClick={()=>void refresh()}><RefreshCw size={18} className={dashboard.isFetching?'animate-spin':''}/></Button><Button size="icon" variant="ghost" className="lg:hidden" aria-label="Sign out" disabled={busy||!!attempt} onClick={onSignOut}><LogOut size={18}/></Button></div></header>
  <main className="max-w-[1550px] mx-auto px-3 sm:px-6 py-5 space-y-4"><div className="rounded-2xl bg-[#123b2e] text-white p-5 sm:p-7 flex flex-wrap justify-between gap-4 items-center"><div className="min-w-0"><p className="text-xs uppercase tracking-widest text-emerald-200">Waiter workspace</p><h1 className="text-3xl sm:text-4xl font-bold tracking-tight mt-1">{current?.title??'Access restricted'}</h1><p className="text-sm text-emerald-100/80 mt-2">{current?.description??'No service permissions assigned.'}</p></div><div className="flex flex-wrap items-center gap-2">{session.memberships.length>1&&<label className="grid text-xs gap-1">Restaurant workspace<select className="select text-foreground" disabled={busy||!!attempt} value={id} onChange={e=>onSwitch(e.target.value)}>{session.memberships.map(m=><option key={m.restaurantId} value={String(m.restaurantId)}>{m.restaurantName??m.restaurantId} ({m.role})</option>)}</select></label>}{writeOrder&&visiblePage!=='compose'&&<Button className="bg-emerald-100 text-emerald-950 hover:bg-emerald-200" onClick={()=>go('compose')}><Plus size={18}/> New order{cart.length?' ('+cart.length+')':''}</Button>}</div></div>
  {notice&&<div role="status" className="border border-emerald-500 bg-card text-sm rounded-xl p-3 flex gap-2 items-start"><CheckCircle2 size={18} className="text-emerald-600 shrink-0"/><span className="flex-1 break-words">{notice}</span>{created&&<Button size="sm" variant="outline" onClick={()=>setDetails(String(created.orderId))}>View order details</Button>}<Button size="sm" variant="ghost" onClick={()=>{setNotice('');setCreated(undefined)}}>Dismiss</Button></div>}
  {error&&!action&&<ErrorBox error={error}/>}
  {readService&&dashboard.isPending?<Empty>Loading current service data…</Empty>:readService&&!safeDashboard?<ErrorBox error={dashboard.error??new Error('Server workspace data could not be verified.')} retry={()=>void dashboard.refetch()}/>:null}
  {!allowedPages.length&&<Empty>Your role has no waiter service permissions. Contact the restaurant owner.</Empty>}
  {visiblePage&&((visiblePage==='compose')||(visiblePage==='history')||guard)&&<motion.div key={visiblePage} initial={reduce?false:{opacity:0,y:6}} animate={{opacity:1,y:0}} transition={{duration:reduce?0:.18}} className="space-y-4">{visiblePage==='overview'?overview():visiblePage==='floor'?floor():visiblePage==='compose'?composer():visiblePage==='ready'?<Section title={'Ready orders · '+ready.length}>{queue(ready)}</Section>:orderRegister(visiblePage==='history')}</motion.div>}
  {readService&&safeDashboard&&<p className="text-xs text-muted-foreground">Last refreshed {dashboard.dataUpdatedAt?new Date(dashboard.dataUpdatedAt).toLocaleTimeString():'—'} · 15-second background refresh · Server permissions enforced</p>}
  </main></div>
  <Dialog open={palette} onOpenChange={setPalette}><DialogContent><DialogTitle className="text-xl font-bold">Find a service page</DialogTitle><DialogDescription className="text-sm text-muted-foreground mb-4">Search available waiter pages. Shortcut Ctrl K.</DialogDescription><Input aria-label="Search service pages" value={navSearch} onChange={e=>setNavSearch(e.target.value)} placeholder="Search pages…"/><div className="mt-3 space-y-1">{allowedPages.filter(p=>p.title.toLowerCase().includes(navSearch.toLowerCase())).map(p=><Button key={p.id} variant="ghost" className="w-full justify-start" onClick={()=>go(p.id)}><p.icon size={18}/>{p.title}</Button>)}</div></DialogContent></Dialog>
  <Dialog open={Boolean(item)} onOpenChange={open=>{if(!open)setItem(undefined)}}><DialogContent>{item&&<ItemOptions key={item.itemId} item={item} currency={currency} onAdd={addLine} onClose={()=>setItem(undefined)}/>}</DialogContent></Dialog>
  <Dialog open={Boolean(action)} onOpenChange={open=>{if(!open&&!busy)setAction(undefined)}}><DialogContent onEscapeKeyDown={e=>{if(busy)e.preventDefault()}} onPointerDownOutside={e=>{if(busy)e.preventDefault()}}><DialogTitle className="text-xl font-bold pr-8">{action?.title}</DialogTitle><DialogDescription className="text-sm text-muted-foreground leading-relaxed my-3">{action?.description}</DialogDescription>{error&&<ErrorBox error={error}/>}<div className="flex justify-end gap-2 mt-5"><Button variant="outline" disabled={busy} onClick={()=>setAction(undefined)}>Back</Button><Button disabled={busy||!action||!can(action.permission)} onClick={()=>action&&void run(action)}>{busy?'Submitting…':'Confirm'}</Button></div></DialogContent></Dialog>
  <Dialog open={Boolean(details)} onOpenChange={v=>{if(!v)setDetails(undefined)}}><DialogContent className="max-w-[720px]"><DialogTitle className="text-xl font-bold pr-8">Order details</DialogTitle><DialogDescription className="text-sm text-muted-foreground mb-4">Server order record, charges, modifiers and status history.</DialogDescription>{detail.isPending?<p>Loading order…</p>:detail.isError?<ErrorBox error={detail.error} retry={()=>void detail.refetch()}/>:detailOrder&&<div className="space-y-4"><div className="flex justify-between items-start gap-2 flex-wrap"><div><strong className="break-all">{detailOrder.orderNumber}</strong><p className="text-sm text-muted-foreground">{detailOrder.tableName||'Counter'} · {detailOrder.orderSource}</p>{detailOrder.sessionId!=null&&<p className="text-xs">Session #{detailOrder.sessionId}</p>}</div><div className="flex gap-2"><Status value={detailOrder.status}/><Status value={detailOrder.paymentStatus}/></div></div>{detailOrder.notes&&<p className="text-sm break-words">Notes: {detailOrder.notes}</p>}
   <div className="space-y-2">{detailOrder.items?.map((i,k)=><div key={i.orderItemId??k} className="rounded-lg border p-3 text-sm"><div className="flex justify-between gap-3"><strong>{i.quantity} × {i.itemName}</strong><strong>{money(i.lineTotal,detailOrder.currency)}</strong></div>{i.variantName&&<p className="text-xs text-muted-foreground">{i.variantName}</p>}{i.addons?.map((a,j)=><p key={j} className="text-xs text-muted-foreground">+ {a.addonName} · {money(a.price,detailOrder.currency)}</p>)}{i.notes&&<p className="text-xs italic break-words">{i.notes}</p>}</div>)}</div>
   <div className="rounded-xl bg-muted p-3 space-y-1 text-sm">{([{label:'Subtotal',value:detailOrder.subtotal},{label:'Tax',value:detailOrder.taxAmount},{label:'Discount',value:detailOrder.discountAmount},{label:'Total',value:detailOrder.totalAmount}]).map(x=><div key={x.label} className="flex justify-between"><span>{x.label}</span><strong>{money(x.value,detailOrder.currency)}</strong></div>)}</div>
   <h3 className="font-semibold">Status history</h3>{detailOrder.statusHistory?.length?detailOrder.statusHistory.map(h=><div key={h.historyId} className="flex justify-between gap-2 flex-wrap text-xs border-b pb-2"><span>{h.oldStatus?h.oldStatus+' → ':''}{h.newStatus}{h.reason?' · '+h.reason:''}</span><span className="text-muted-foreground">{dateLabel(h.createdAt)}</span></div>):<p className="text-sm text-muted-foreground">No status history returned.</p>}
   {guard&&canServe(detailOrder,permissions)&&<Button disabled={busy} onClick={()=>{setDetails(undefined);transition(detailOrder)}}>Mark served</Button>}{guard&&canComplete(detailOrder,permissions)&&<Button disabled={busy} onClick={()=>{setDetails(undefined);transition(detailOrder,true)}}>Complete paid order</Button>}</div>}</DialogContent></Dialog>
 </div>
}
