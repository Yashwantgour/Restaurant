import type {Order,Table,Item,Category} from './api'
export type Id=string|number
export type Variant={variantId:Id;name:string;priceDelta:string;isActive?:boolean}
export type Addon={addonId:Id;name:string;price:string;isActive?:boolean}
export type WaiterItem=Item&{categoryId?:Id;imageUrl?:string;variants?:Variant[];addOns?:Addon[]}
export type WaiterCategory=Omit<Category,'items'>&{isActive?:boolean;items?:WaiterItem[]}
export type WaiterTable=Table&{activeOrderCount:number;readyOrderCount:number}
export type WaiterOrder=Order&{tableId?:Id;sessionId?:Id;orderSource?:string;notes?:string;discountAmount?:string;items?:{orderItemId:Id;itemName:string;variantName?:string;quantity:number;unitPrice:string;lineTotal:string;notes?:string;addons?:{addonName:string;price:string}[]}[];statusHistory?:{historyId:Id;oldStatus?:string;newStatus:string;createdAt?:string;reason?:string}[]}
export type WaiterDashboard={restaurantId?:Id;tables:WaiterTable[];activeOrders:WaiterOrder[];readyOrders:WaiterOrder[];servedOrders:WaiterOrder[]}
export type DiningSession={sessionId:Id;restaurantId:Id;tableId:Id;tableName:string;status:string;openedAt?:string}
export type CartLine={key:string;itemId:number;name:string;variantId?:number;variantName?:string;addonIds:number[];addonNames:string[];quantity:number;unitMinor:number;notes:string}
export type OrderDraft={tableId:string;sessionId:string;notes:string;customerName:string;customerPhone:string;customerEmail:string}
export type StaffOrderPayload={orderSource:'WAITER_POS';idempotencyKey:string;tableId?:number;sessionId?:number;notes?:string;customer?:{name:string;phone?:string;email?:string};items:{itemId:number;variantId?:number;addonIds:number[];quantity:number;notes?:string}[]}
export const tableStatuses=['AVAILABLE','OCCUPIED','RESERVED','INACTIVE'] as const
export const activeStatuses=['PLACED','ACCEPTED','PREPARING','READY','SERVED'] as const
export const emptyDraft:OrderDraft={tableId:'',sessionId:'',notes:'',customerName:'',customerPhone:'',customerEmail:''}
export function positiveId(value:Id){const n=Number(value);if(!/^\d+$/.test(String(value))||!Number.isSafeInteger(n)||n<1)throw new Error('Invalid resource ID. Refresh and try again.');return n}
export function minor(value:string|number|undefined){const val=String(value??'');if(!/^-?\d+(?:\.\d{1,2})?$/.test(val))throw new Error('Invalid menu price. Refresh the catalog.');const n=Math.round(Number(val)*100);if(!Number.isSafeInteger(n))throw new Error('Invalid menu price.');return n}
export function makeLine(item:WaiterItem,variantId:string,addonIds:string[],quantity:number,notes:string,key:string):CartLine{
 if(item.availabilityStatus!=='AVAILABLE')throw new Error('This item is unavailable.')
 if(!Number.isSafeInteger(quantity)||quantity<1||quantity>99)throw new Error('Quantity must be 1–99.')
 if(new Set(addonIds).size!==addonIds.length||addonIds.length>20)throw new Error('Choose up to 20 unique add-ons.')
 const variant=variantId?item.variants?.find(v=>String(v.variantId)===variantId&&v.isActive!==false):undefined
 if(variantId&&!variant)throw new Error('Variant is no longer available.')
 const addons=addonIds.map(id=>{const a=item.addOns?.find(x=>String(x.addonId)===id&&x.isActive!==false);if(!a)throw new Error('Add-on is no longer available.');return a})
 const unit=minor(item.price)+(variant?minor(variant.priceDelta):0)+addons.reduce((n,a)=>n+minor(a.price),0)
 if(unit<0||!Number.isSafeInteger(unit*quantity))throw new Error('Invalid line price.')
 return {key,itemId:positiveId(item.itemId),name:item.name,...(variant?{variantId:positiveId(variant.variantId),variantName:variant.name}:{}),addonIds:addons.map(a=>positiveId(a.addonId)),addonNames:addons.map(a=>a.name),quantity,unitMinor:unit,notes:cleanNote(notes)}
}
export function cleanNote(s:string){const value=s.trim();if(new TextEncoder().encode(value).length>500||/[\x00-\x1f\x7f]/.test(value))throw new Error('Notes must be at most 500 UTF-8 bytes without line breaks or control characters.');return value}
export function makeOrderPayload(lines:CartLine[],draft:OrderDraft,key:string):StaffOrderPayload{
 if(!lines.length||lines.length>50)throw new Error('An order needs 1–50 lines.')
 if(!/^[A-Za-z0-9_.:-]{8,128}$/.test(key))throw new Error('Invalid order request key.')
 if(draft.sessionId&&!draft.tableId)throw new Error('Select a table when using a dining session.')
 const name=draft.customerName.trim(),phone=draft.customerPhone.trim(),email=draft.customerEmail.trim()
 if((phone||email)&&!name)throw new Error('Customer name is required with contact details.')
 if(name&&name.length<2)throw new Error('Customer name must contain at least 2 characters.')
 const notes=cleanNote(draft.notes)
 return {orderSource:'WAITER_POS',idempotencyKey:key,...(draft.tableId?{tableId:positiveId(draft.tableId)}:{}),...(draft.sessionId?{sessionId:positiveId(draft.sessionId)}:{}),...(notes?{notes}:{}),...(name?{customer:{name,...(phone?{phone}:{}),...(email?{email}:{})}}:{}),items:lines.map(l=>{
 if(!Number.isSafeInteger(l.quantity)||l.quantity<1||l.quantity>99||l.addonIds.length>20||new Set(l.addonIds).size!==l.addonIds.length)throw new Error('Invalid cart line.')
 return {itemId:positiveId(l.itemId),...(l.variantId?{variantId:positiveId(l.variantId)}:{}),addonIds:l.addonIds.map(positiveId),quantity:l.quantity,...(l.notes?{notes:cleanNote(l.notes)}:{})}
 })}
}
export function subtotal(lines:CartLine[]){return lines.reduce((n,l)=>n+l.unitMinor*l.quantity,0)/100}
export function canServe(order:WaiterOrder,permissions:string[]){return order.status==='READY'&&permissions.includes('orders.serve')}
export function canComplete(order:WaiterOrder,permissions:string[]){return order.status==='SERVED'&&order.paymentStatus==='PAID'&&permissions.includes('orders.serve')}
export function catalogItems(categories:WaiterCategory[]){return categories.filter(c=>c.isActive!==false).flatMap(c=>(c.items??[]).map(item=>({...item,categoryName:item.categoryName??c.name,categoryId:item.categoryId??c.categoryId})))}
export function matchingOrders(orders:WaiterOrder[],status:string,table:string){return orders.filter(o=>(!status||o.status===status)&&(!table||(table==='counter'?o.tableId==null:String(o.tableId)===table)))}
