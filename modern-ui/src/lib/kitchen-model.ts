// KitchenEventHub::ticketToJson and KitchenRepository::isAllowedTicketTransition.
export const stages=['PENDING','ACCEPTED','PREPARING','READY'] as const
export type Stage=typeof stages[number]
export type Target='ACCEPTED'|'PREPARING'|'READY'
export type TicketItem={ticketItemId:number|string;orderItemId:number|string;itemId:number|string;itemName:string;variantName?:string;quantity:number;status:string;notes?:string;addons?:{addonName:string;addonId?:number|string;orderItemAddonId?:number|string}[]}
export type Ticket={ticketId:number|string;restaurantId:number|string;orderId:number|string;orderNumber:string;orderSource:string;tableId?:number|string;tableName?:string;status:string;orderStatus:string;priority:number;notes?:string;createdAt:string;startedAt?:string;readyAt?:string;items:TicketItem[]}
export type TicketList={tickets:Ticket[]}
const activeOrders=['PLACED','ACCEPTED','PREPARING','READY']
export const stageLabels:Record<Stage,string>={PENDING:'New orders',ACCEPTED:'Accepted',PREPARING:'Preparing',READY:'Ready for pickup'}
export function safeId(value:unknown):string{
 const s=String(value??'')
 if(!/^[1-9]\d{0,18}$/.test(s)||typeof value==='number'&&!Number.isSafeInteger(value))throw new Error('Invalid server ticket identifier.')
 return s
}
export function verifyTicket(value:unknown,tenant:string,id?:string):Ticket{
 if(!value||typeof value!=='object')throw new Error('Invalid kitchen ticket response.')
 const t=value as Ticket
 if(safeId(t.restaurantId)!==tenant||id!==undefined&&safeId(t.ticketId)!==id)throw new Error('Kitchen ticket does not belong to this workspace.')
 safeId(t.ticketId);safeId(t.orderId)
 if(typeof t.orderNumber!=='string'||typeof t.orderSource!=='string'||typeof t.createdAt!=='string'||typeof t.priority!=='number'||[t.tableName,t.notes,t.startedAt,t.readyAt].some(x=>x!=null&&typeof x!=='string')||typeof t.status!=='string'||typeof t.orderStatus!=='string'||!Array.isArray(t.items)||t.items.some(i=>!i||typeof i.itemName!=='string'||[i.variantName,i.notes].some(x=>x!=null&&typeof x!=='string')||!Number.isSafeInteger(i.quantity)||i.quantity<1||i.addons!==undefined&&(!Array.isArray(i.addons)||i.addons.some(a=>!a||typeof a.addonName!=='string'))))throw new Error('Incomplete kitchen ticket response.')
 return t
}
export function verifyList(value:unknown,tenant:string):Ticket[]{
 if(!value||typeof value!=='object'||!Array.isArray((value as TicketList).tickets))throw new Error('Invalid kitchen ticket list.')
 const tickets=(value as TicketList).tickets.map(t=>verifyTicket(t,tenant))
 if(new Set(tickets.map(t=>String(t.ticketId))).size!==tickets.length)throw new Error('Duplicate kitchen tickets in server response.')
 return tickets
}
export function isActive(t:Ticket){return (stages as readonly string[]).includes(t.status)&&activeOrders.includes(t.orderStatus)}
export function allowedTargets(t:Ticket,permissions:readonly string[]):Target[]{
 if(!permissions.includes('kitchen.update')||!permissions.includes('kitchen.read')||!isActive(t))return []
 if(t.status==='PENDING')return ['ACCEPTED','PREPARING']
 if(t.status==='ACCEPTED')return ['PREPARING']
 if(t.status==='PREPARING')return ['READY']
 return []
}
export const actionNames:Record<Target,string>={ACCEPTED:'Accept',PREPARING:'Start prep',READY:'Mark ready'}
export function transitionRequest(t:Ticket,target:Target,permissions:readonly string[],reason:string){
 if(!allowedTargets(t,permissions).includes(target))throw new Error('This kitchen transition is no longer permitted.')
 const clean=reason.trim()
 if(new TextEncoder().encode(clean).length>255||/[\u0000-\u001f\u007f]/.test(clean))throw new Error('Reason must be at most 255 UTF-8 bytes without control characters.')
 const path='/kitchen/tickets/'+safeId(t.ticketId)
 return target==='ACCEPTED'?{path:path+'/status',method:'PATCH' as const,body:{status:'ACCEPTED',...(clean?{reason:clean}:{})}}:{path:path+(target==='PREPARING'?'/start':'/ready'),method:'POST' as const,body:clean?{reason:clean}:{}}
}
export function elapsed(start:string|undefined,end:number):number|null{
 if(!start)return null
 const from=Date.parse(start)
 return Number.isFinite(from)&&Number.isFinite(end)&&end>=from?Math.floor((end-from)/1000):null
}
export function duration(seconds:number|null){if(seconds===null)return '—';return Math.floor(seconds/60)+'m '+String(seconds%60).padStart(2,'0')+'s'}
export function prepDuration(t:Ticket,now:number){return elapsed(t.startedAt,t.readyAt?Date.parse(t.readyAt):t.status==='PREPARING'?now:NaN)}
export function age(t:Ticket,now:number){return elapsed(t.createdAt,now)}
export function overdue(t:Ticket,now:number,target:number){const a=age(t,now);return isActive(t)&&t.status!=='READY'&&a!==null&&a>=target*60}
export function sortTickets(tickets:Ticket[],mode:'priority'|'oldest'|'newest'){
 return [...tickets].sort((a,b)=>{const d=(Date.parse(a.createdAt)||0)-(Date.parse(b.createdAt)||0);return (mode==='priority'?(Number(b.priority)||0)-(Number(a.priority)||0):0)||(mode==='newest'?-d:d)||String(a.ticketId).localeCompare(String(b.ticketId),undefined,{numeric:true})})
}
export function matches(t:Ticket,query:string,source:string){
 const hay=[t.ticketId,t.orderNumber,t.tableName,t.orderSource,t.notes,...t.items.flatMap(i=>[i.itemName,i.variantName,i.notes,...(i.addons??[]).map(a=>a.addonName)])].join(' ').toLowerCase()
 return (!source||t.orderSource===source)&&hay.includes(query.trim().toLowerCase())
}
export function productionTotals(tickets:Ticket[]){
 const totals=new Map<string,{item:string;variant:string;quantity:number;tickets:Set<string>}>()
 for(const t of tickets.filter(t=>isActive(t)&&t.status!=='READY'))for(const i of t.items){
  const key=JSON.stringify([String(i.itemId),i.itemName,i.variantName??''])
  const row=totals.get(key)??{item:i.itemName,variant:i.variantName??'Standard',quantity:0,tickets:new Set<string>()}
  row.quantity+=i.quantity;row.tickets.add(String(t.ticketId));totals.set(key,row)
 }
 return [...totals.values()].map(r=>({...r,tickets:r.tickets.size})).sort((a,b)=>b.quantity-a.quantity||a.item.localeCompare(b.item))
}
export function eventRefresh(value:unknown,tenant:string){
 if(!value||typeof value!=='object')return false
 const m=value as {restaurantId?:unknown;type?:unknown}
 return String(m.restaurantId)===tenant&&typeof m.type==='string'&&(m.type==='CONNECTED'||m.type==='SYNC_SNAPSHOT'||m.type==='NEW_ORDER'||m.type.startsWith('ORDER_'))
}
