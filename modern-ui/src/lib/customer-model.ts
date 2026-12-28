export type Landing={slug:string;qr:string;expectsQr:boolean}
export type Variant={variantId:number;name:string;priceDelta:string}
export type Addon={addonId:number;name:string;price:string}
export type Dish={itemId:number;name:string;description:string;imageUrl?:string;price:string;dietaryLabel:string;availabilityStatus:string;variants:Variant[];addOns:Addon[]}
export type Category={categoryId:number;name:string;items:Dish[]}
export type Menu={restaurant:{slug:string;restaurantName:string;currency:string;taxRatePercent:string};categories:Category[]}
export type Table={tableName:string;capacity:number;status:string}
export type Dining={slug:string;table:Table;sessionToken:string;qr:string}
export type Line={key:string;itemId:number;name:string;variantId?:number;variantName?:string;addonIds:number[];addonNames:string[];quantity:number;notes:string;unit:number}
export type Contact={name:string;phone:string;email:string;notes:string}
export type Order={orderId:number;restaurantId:number;sessionId:number;tableName:string;orderNumber:string;status:string;paymentStatus:string;currency:string;subtotal:string;taxAmount:string;discountAmount:string;totalAmount:string;createdAt:string;items:{itemName:string;variantName?:string;quantity:number;lineTotal:string;addons:{addonName:string;price:string}[]}[];statusHistory:{newStatus:string;createdAt:string;reason?:string}[]}
export type Pending={slug:string;tableName:string;key:string;recovery:string;qr:string;sessionToken:string;body:Record<string,unknown>;expected?:{restaurantId:number;sessionId:number}}
export const stages=['PLACED','ACCEPTED','PREPARING','READY','SERVED','COMPLETED'] as const
const obj=(v:unknown):Record<string,unknown>=>{if(!v||typeof v!=='object'||Array.isArray(v))throw Error('Unexpected server response.');return v as Record<string,unknown>}
const list=(v:unknown):unknown[]=>{if(!Array.isArray(v))throw Error('Unexpected server list.');return v}
const str=(v:unknown):string=>{if(typeof v!=='string'||!v.trim())throw Error('Missing server field.');return v}
const opt=(v:unknown)=>typeof v==='string'?v:undefined
const id=(v:unknown):number=>{if(typeof v!=='number'||!Number.isSafeInteger(v)||v<=0)throw Error('Invalid server ID.');return v}
const unique=<T>(a:T[],key:(v:T)=>number)=>{if(new Set(a.map(key)).size!==a.length)throw Error('Duplicate server IDs.');return a}
export const validSlug=(s:string)=>s.length>=2&&s.length<=120&&/^[a-z0-9]+(?:-[a-z0-9]+)*$/.test(s)
export const validToken=(s:string)=>s.length>=16&&s.length<=256&&/^[A-Za-z0-9_-]+$/.test(s)
export function cents(v:unknown,signed=false){if(typeof v!=='string'||!/^[-]?\d{1,10}(?:\.\d{1,2})?$/.test(v)||(!signed&&v.startsWith('-')))throw Error('Invalid decimal amount.');const [w,f='']=v.replace(/^-/,'').split('.');return (Number(w)*100+Number(f.padEnd(2,'0')))*(v.startsWith('-')?-1:1)}
const dec=(v:unknown,sign=false)=>{cents(v,sign);return v as string}
const curr=(v:unknown)=>{if(typeof v!=='string'||! /^[A-Z]{3}$/.test(v))throw Error('Invalid currency.');return v}
export const price=(n:number,c:string)=>new Intl.NumberFormat('en-IN',{style:'currency',currency:c,minimumFractionDigits:2,maximumFractionDigits:2}).format(n/100)
export function cleanText(v:string,max:number,label:string){const s=v.trim();if(new TextEncoder().encode(s).length>max||/[\x00-\x1f\x7f]/.test(s))throw Error(label+' is too long or invalid.');return s}
export function imageUrl(v?:string){if(!v)return undefined;try{const u=new URL(v,location.origin);return ((u.origin===location.origin&&['http:','https:'].includes(u.protocol))||u.protocol==='https:')&&!u.username&&!u.password?u.href:undefined}catch{return undefined}}
export function parseQr(v:unknown,slug:string){const x=obj(v),r=obj(x.restaurant),t=obj(x.table),s=str(r.slug);if(x.valid!==true||!validSlug(s)||(slug&&slug!==s)||!Number.isInteger(t.capacity)||Number(t.capacity)<1||!['AVAILABLE','OCCUPIED','RESERVED'].includes(String(t.status)))throw Error('QR does not match a valid restaurant table.');return {slug:s,table:{tableName:str(t.tableName),capacity:Number(t.capacity),status:str(t.status)}}}
export function parseMenu(v:unknown,slug:string):Menu{
 const x=obj(v),r=obj(x.restaurant);if(r.slug!==slug||!validSlug(slug))throw Error('Restaurant menu does not match this link.')
 const tax=dec(r.taxRatePercent);if(cents(tax)>10000)throw Error('Invalid tax rate.')
 const categories=unique(list(x.categories).map(v=>{const c=obj(v);return {categoryId:id(c.categoryId),name:str(c.name),items:unique(list(c.items).map(v=>{const i=obj(v);return {itemId:id(i.itemId),name:str(i.name),description:opt(i.description)||'',imageUrl:opt(i.imageUrl),price:dec(i.price),dietaryLabel:str(i.dietaryLabel),availabilityStatus:str(i.availabilityStatus),variants:unique(list(i.variants).map(v=>{const a=obj(v);return {variantId:id(a.variantId),name:str(a.name),priceDelta:dec(a.priceDelta,true)}}),a=>a.variantId),addOns:unique(list(i.addOns).map(v=>{const a=obj(v);return {addonId:id(a.addonId),name:str(a.name),price:dec(a.price)}}),a=>a.addonId)}}),i=>i.itemId)}}),c=>c.categoryId)
 unique(categories.flatMap(c=>c.items),i=>i.itemId);return {restaurant:{slug,restaurantName:str(r.restaurantName),currency:curr(r.currency),taxRatePercent:tax},categories}
}
export function parseSession(v:unknown,t:Table){const x=obj(v),s=obj(x.session),token=str(x.sessionToken);if(!validToken(token)||s.tableName!==t.tableName||s.status!=='OPEN')throw Error('Dining session could not be verified.');return token}
export function makeLine(d:Dish,key:string,qty:number,variantId:number|undefined,addonIds:number[],notes:string):Line{
 if(d.availabilityStatus!=='AVAILABLE'||!Number.isInteger(qty)||qty<1||qty>99)throw Error('Dish unavailable or quantity invalid.')
 const variant=d.variants.find(v=>v.variantId===variantId);if(variantId!==undefined&&!variant)throw Error('Variant unavailable.')
 if(addonIds.length>20||new Set(addonIds).size!==addonIds.length)throw Error('Choose at most 20 unique add-ons.')
 const addons=addonIds.map(id=>{const a=d.addOns.find(a=>a.addonId===id);if(!a)throw Error('Add-on unavailable.');return a})
 return {key,itemId:d.itemId,name:d.name,variantId,variantName:variant?.name,addonIds:[...addonIds],addonNames:addons.map(a=>a.name),quantity:qty,notes:cleanText(notes,300,'Item notes'),unit:Math.max(0,cents(d.price)+(variant?cents(variant.priceDelta,true):0))+addons.reduce((n,a)=>n+cents(a.price),0)}
}
export function totals(lines:Line[],tax:string){const subtotal=lines.reduce((n,l)=>n+l.unit*l.quantity,0);if(!Number.isSafeInteger(subtotal)||subtotal>999999999999)throw Error('Order value too large.');const t=Number((BigInt(subtotal)*BigInt(cents(tax))+5000n)/10000n),total=subtotal+t;if(total>999999999999)throw Error('Order total too large.');return {subtotal,tax:t,total,count:lines.reduce((n,l)=>n+l.quantity,0)}}
export function currentCart(m:Menu,lines:Line[]){return lines.map(l=>{const d=m.categories.flatMap(c=>c.items).find(i=>i.itemId===l.itemId);if(!d)throw Error('A cart item is no longer on the menu.');return makeLine(d,l.key,l.quantity,l.variantId,l.addonIds,l.notes)})}
export function payload(lines:Line[],contact:Contact,sessionToken:string){
 if(lines.length<1||lines.length>50)throw Error('Choose 1–50 cart lines.')
 const items=lines.map(l=>({itemId:l.itemId,quantity:l.quantity,...(l.variantId?{variantId:l.variantId}:{}),...(l.addonIds.length?{addonIds:l.addonIds}:{}),...(l.notes?{notes:l.notes}:{})}))
 const name=contact.name.trim(),phone=contact.phone.trim(),email=contact.email.trim(),notes=cleanText(contact.notes,500,'Order notes');let customer:Record<string,string>|undefined
 if(name||phone||email){if([...name].length<2||[...name].length>150||/[\x00-\x1f\x7f]/.test(name))throw Error('Enter a name (2–150 characters) for optional contact details.')
 if(phone){const digits=phone.replace(/\D/g,'');let depth=0;for(const c of phone){if(c==='(')depth++;if(c===')')depth--;if(depth<0)throw Error('Invalid phone.')}if(depth||!/^\+?[0-9() -]{6,32}$/.test(phone)||digits.length<6||digits.length>15)throw Error('Invalid phone (6–15 digits).')}
 if(email&&(email.length>254||!/^\S+@[^\s@]+\.[^\s@]+$/.test(email)))throw Error('Invalid email.');customer={name,...(phone?{phone}:{}),...(email?{email}:{})}}
 return {items,...(sessionToken?{sessionToken}:{}),...(notes?{notes}:{}),...(customer?{customer}:{})}
}
export function randomHex(){return Array.from(crypto.getRandomValues(new Uint8Array(32)),x=>x.toString(16).padStart(2,'0')).join('')}
export function freezeOrder(d:Dining,lines:Line[],contact:Contact,expected?:Pending['expected']):Pending{if(!d.sessionToken&&!d.qr)throw Error('Scan a valid table QR.');return {slug:d.slug,tableName:d.table.tableName,key:'ord-'+randomHex(),sessionToken:d.sessionToken,qr:d.sessionToken?'':d.qr,recovery:d.sessionToken?'':randomHex(),body:payload(lines,contact,d.sessionToken),expected}}
export function parseOrder(v:unknown,scope:{tableName:string;expected?:Pending['expected'];orderId?:number;orderNumber?:string}):Order{
 const o=obj(obj(v).order),restaurantId=id(o.restaurantId),sessionId=id(o.sessionId),orderId=id(o.orderId),orderNumber=str(o.orderNumber)
 if(o.orderSource!=='QR_CUSTOMER'||o.tableName!==scope.tableName||(scope.orderId!==undefined&&scope.orderId!==orderId)||(scope.orderNumber!==undefined&&scope.orderNumber!==orderNumber)||(scope.expected&&(scope.expected.restaurantId!==restaurantId||scope.expected.sessionId!==sessionId)))throw Error('Order response is outside this dining session.')
 const status=str(o.status),paymentStatus=str(o.paymentStatus);if(![...stages,'CANCELLED'].includes(status as typeof stages[number])||!['UNPAID','PARTIAL','PAID','REFUNDED'].includes(paymentStatus))throw Error('Unknown order status.')
 return {orderId,restaurantId,sessionId,tableName:scope.tableName,orderNumber,status,paymentStatus,currency:curr(o.currency),subtotal:dec(o.subtotal),taxAmount:dec(o.taxAmount),discountAmount:dec(o.discountAmount),totalAmount:dec(o.totalAmount),createdAt:str(o.createdAt),items:list(o.items).map(v=>{const i=obj(v);return {itemName:str(i.itemName),variantName:opt(i.variantName),quantity:id(i.quantity),lineTotal:dec(i.lineTotal),addons:list(i.addons).map(a=>{const x=obj(a);return {addonName:str(x.addonName),price:dec(x.price)}})}}),statusHistory:list(o.statusHistory).map(v=>{const h=obj(v);return {newStatus:str(h.newStatus),createdAt:str(h.createdAt),reason:opt(h.reason)}})}
}
export function placed(v:unknown,p:Pending){const order=parseOrder(v,{tableName:p.tableName,expected:p.expected});const sessionToken=p.sessionToken||str(obj(v).sessionToken);if(!validToken(sessionToken))throw Error('Tracking token missing.');return {order,sessionToken}}
export const terminal=(s:string)=>s==='COMPLETED'||s==='CANCELLED'
