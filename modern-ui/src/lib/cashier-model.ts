// Contracts: BillingController / BillingService / JsonSerializers.
// Monetary values are server decimal strings; only exact hundredths are aggregated.
export type Id=string|number
export type Line={orderItemId?:Id;itemName:string;variantName?:string;quantity:number;unitPrice:string;lineTotal:string;notes?:string;addons?:{addonName:string;price?:string}[]}
export type BillingOrder={restaurantId:Id;orderId:Id;orderNumber:string;tableName?:string;orderSource?:string;status:string;paymentStatus:string;hasInvoice:boolean;currency:string;subtotal:string;discountAmount:string;taxAmount:string;totalAmount:string;createdAt?:string;items:Line[]}
export type BillingInvoice={restaurantId:Id;invoiceId:Id;orderId:Id;orderNumber:string;invoiceNumber:string;orderStatus:string;paymentStatus:string;status:string;currency:string|null;subtotal:string;discountAmount:string;taxAmount:string;totalAmount:string;tableName?:string;issuedAt:string;receiptFooter?:string;items:Line[]}
export type EventRow={eventId:Id;providerEventId:string;eventType:string;processedAt:string}
export type BillingPayment={restaurantId:Id;paymentId:Id;orderId:Id;invoiceId?:Id;orderNumber:string;method:string;provider:string;providerOrderId?:string;providerPaymentId?:string;amount:string;currency:string;status:string;createdAt?:string;updatedAt?:string;events:EventRow[]}
export type RefundRow={requestId:Id;paymentId:Id;requestedBy:Id;decidedBy?:Id;reason:string;status:string;requestedAt?:string;decisionNote?:string;decidedAt?:string}
export type RefundList={requests:RefundRow[];canRequest:boolean;canApprove:boolean;actorId:Id}
export const methods=['CASH','CARD','UPI','ONLINE'] as const
export type Method=typeof methods[number]
export function idNumber(v:unknown){const n=Number(v);if(!/^[1-9]\d*$/.test(String(v??''))||!Number.isSafeInteger(n)||n<=0)throw Error('Invalid server record identifier.');return n}
export function cents(v:unknown):bigint{
 if(typeof v!=='string'||!/^\d{1,16}(?:\.\d{1,2})?$/.test(v))throw Error('Invalid monetary value from server or input.')
 const [whole,part='']=v.split('.');return BigInt(whole)*100n+BigInt(part.padEnd(2,'0'))
}
export function decimal(v:bigint){return (v/100n).toString()+'.'+(v%100n).toString().padStart(2,'0')}
export function currencyValid(c:unknown):c is string{return typeof c==='string'&&/^[A-Z]{3}$/.test(c)}
export function money(v:string|bigint|undefined,c?:string|null){try{const n=typeof v==='bigint'?v:cents(v);const whole=(n/100n).toLocaleString(c==='INR'?'en-IN':'en-US');const value=whole+'.'+(n%100n).toString().padStart(2,'0');return c==='INR'?'₹'+value:currencyValid(c)?c+' '+value:value+' (currency unknown)'}catch{return '—'}}
function object(v:unknown){if(!v||typeof v!=='object'||Array.isArray(v))throw Error('Invalid billing response.');return v as Record<string,unknown>}
function text(v:unknown){if(typeof v!=='string')throw Error('Incomplete billing record.');return v}
function optionalText(v:unknown){if(v!=null)text(v)}
function checkTenant(v:Record<string,unknown>,id:string){if(String(idNumber(v.restaurantId))!==id)throw Error('Billing record belongs to a different restaurant.')}
function validateLines(v:unknown){if(!Array.isArray(v))throw Error('Invalid bill line items.');for(const x of v){const i=object(x);text(i.itemName);optionalText(i.variantName);optionalText(i.notes);if(!Number.isSafeInteger(i.quantity)||Number(i.quantity)<1)throw Error('Invalid bill quantity.');cents(i.unitPrice);cents(i.lineTotal);if(i.addons!==undefined){if(!Array.isArray(i.addons))throw Error('Invalid add-ons.');for(const a of i.addons){text(object(a).addonName)}}}}
function validateTotals(v:Record<string,unknown>){for(const k of ['subtotal','discountAmount','taxAmount','totalAmount'])cents(v[k])}
export function verifyOrder(value:unknown,tenant:string):BillingOrder{
 const o=object(value);checkTenant(o,tenant);idNumber(o.orderId);text(o.orderNumber);text(o.status);text(o.paymentStatus);optionalText(o.tableName);if(!currencyValid(o.currency)||typeof o.hasInvoice!=='boolean')throw Error('Incomplete order currency or invoice status.')
 validateTotals(o);validateLines(o.items);return value as BillingOrder
}
export function verifyInvoice(value:unknown,tenant:string,orderId:Id,invoiceId?:Id):BillingInvoice{
 const i=object(value);checkTenant(i,tenant);idNumber(i.invoiceId);if(idNumber(i.orderId)!==idNumber(orderId)||(invoiceId!=null&&idNumber(i.invoiceId)!==idNumber(invoiceId)))throw Error('Invoice does not match the selected record.')
 for(const k of ['invoiceNumber','orderNumber','orderStatus','paymentStatus','status','issuedAt'])text(i[k]);if(i.currency!==null&&!currencyValid(i.currency))throw Error('Invalid invoice currency.')
 optionalText(i.tableName);optionalText(i.receiptFooter);validateTotals(i);validateLines(i.items);return value as BillingInvoice
}
export function verifyPayment(value:unknown,tenant:string,paymentId?:Id,orderId?:Id):BillingPayment{
 const p=object(value);checkTenant(p,tenant);idNumber(p.paymentId);idNumber(p.orderId)
 if(paymentId!=null&&idNumber(p.paymentId)!==idNumber(paymentId)||orderId!=null&&idNumber(p.orderId)!==idNumber(orderId))throw Error('Payment does not match the selected record.')
 if(p.invoiceId!=null)idNumber(p.invoiceId);for(const k of ['orderNumber','method','provider','status'])text(p[k]);optionalText(p.providerOrderId);optionalText(p.providerPaymentId)
 if(!currencyValid(p.currency))throw Error('Invalid payment currency.');cents(p.amount);if(!Array.isArray(p.events))throw Error('Invalid payment events.')
 for(const e of p.events){const a=object(e);idNumber(a.eventId);text(a.eventType);text(a.providerEventId);text(a.processedAt)}
 return value as BillingPayment
}
function unique<T>(rows:T[],key:(t:T)=>Id){if(new Set(rows.map(r=>String(key(r)))).size!==rows.length)throw Error('Duplicate records in billing response.');return rows}
export function ordersFrom(value:unknown,tenant:string){const v=object(value);if(!Array.isArray(v.orders))throw Error('Invalid billing order list.');return unique(v.orders.map(o=>verifyOrder(o,tenant)),o=>o.orderId).filter(o=>o.status!=='CANCELLED')}
export function paymentsFrom(value:unknown,tenant:string,orderId?:Id){const v=object(value);if(!Array.isArray(v.payments))throw Error('Invalid payment list.');return unique(v.payments.map(p=>verifyPayment(p,tenant,undefined,orderId)),p=>p.paymentId)}
export function verifyRefund(value:unknown,paymentId?:Id):RefundRow{const q=object(value);idNumber(q.requestId);idNumber(q.paymentId);idNumber(q.requestedBy);if(paymentId!=null&&idNumber(q.paymentId)!==idNumber(paymentId))throw Error('Refund request does not match payment.');text(q.reason);text(q.status);optionalText(q.decisionNote);return value as RefundRow}
export function refundsFrom(value:unknown):RefundList{const v=object(value);if(!Array.isArray(v.requests)||typeof v.canRequest!=='boolean'||typeof v.canApprove!=='boolean')throw Error('Invalid refund register.');idNumber(v.actorId);return {requests:unique(v.requests.map(x=>verifyRefund(x)),x=>x.requestId),canRequest:v.canRequest,canApprove:v.canApprove,actorId:v.actorId as Id}}
export function sameId(a:Id,b:Id){return idNumber(a)===idNumber(b)}
export function orderPayments(o:BillingOrder,p:BillingPayment[]){return p.filter(x=>sameId(x.orderId,o.orderId))}
export function hasBlockingPayment(o:BillingOrder,p:BillingPayment[]){return orderPayments(o,p).some(x=>['PENDING','SUCCEEDED','REFUNDED'].includes(x.status))}
export function canBill(o:BillingOrder,p:BillingPayment[],perms:string[]){return perms.includes('billing.read')&&perms.includes('billing.manage')&&o.status!=='CANCELLED'&&o.paymentStatus==='UNPAID'&&!hasBlockingPayment(o,p)}
export function canCollect(o:BillingOrder,i:BillingInvoice,p:BillingPayment[],perms:string[]){return canBill(o,p,perms)&&sameId(o.orderId,i.orderId)&&i.status==='ISSUED'&&i.paymentStatus==='UNPAID'&&i.orderStatus!=='CANCELLED'&&currencyValid(i.currency)&&cents(i.totalAmount)>0n}
export function discountBody(kind:'none'|'amount'|'percent',value:string,subtotal:string){
 if(kind==='none')return {}
 const n=cents(value.trim());if(kind==='amount'&&n>cents(subtotal))throw Error('Discount exceeds order subtotal.');if(kind==='percent'&&n>10000n)throw Error('Discount percentage must be 0–100.')
 return kind==='amount'?{discountAmount:decimal(n)}:{discountPercent:decimal(n)}
}
export function paymentBody(o:BillingOrder,i:BillingInvoice,p:BillingPayment[],perms:string[],method:Method,received:boolean){
 if(!canCollect(o,i,p,perms))throw Error('This invoice cannot be collected. Refresh billing records.')
 if(!methods.includes(method))throw Error('Invalid payment method.')
 if(method!=='ONLINE'&&!received)throw Error('Confirm the actual full payment was received.')
 return {orderId:idNumber(o.orderId),method,amount:decimal(cents(i.totalAmount))}
}
export function refundEligible(p:BillingPayment,r:RefundList,perms:string[]){return perms.includes('billing.read')&&perms.includes('billing.refund.request')&&r.canRequest&&p.invoiceId!=null&&p.status==='SUCCEEDED'&&p.provider==='MANUAL'&&['CASH','CARD','UPI'].includes(p.method)&&cents(p.amount)>0n&&!r.requests.some(q=>sameId(q.paymentId,p.paymentId)&&['PENDING','APPROVING','APPROVED'].includes(q.status))}
export function refundReason(value:string){const s=value.trim();if(!s||new TextEncoder().encode(s).length>240||/[\u0000-\u001f\u007f]/.test(s))throw Error('Refund reason is required (1–240 UTF-8 bytes, no control characters).');return s}
export function canVerify(p:BillingPayment,perms:string[]){return p.method==='ONLINE'&&p.provider==='RAZORPAY'&&['PENDING','FAILED'].includes(p.status)&&perms.includes('billing.read')&&perms.includes('billing.manage')}
export function verificationBody(p:BillingPayment,perms:string[],event:string,signature:string){
 if(!canVerify(p,perms))throw Error('This payment cannot be verified in the cashier console.')
 if(!event.trim()||!signature.trim()||new TextEncoder().encode(event).length>262144||signature.length>512)throw Error('Supply an intact signed provider event and signature.')
 try{const o=JSON.parse(event);if(!o||typeof o!=='object'||Array.isArray(o))throw Error()}catch{throw Error('Provider event must be its original JSON object text.')}
 return {paymentId:idNumber(p.paymentId),providerEvent:event,signature:signature.trim()}
}
export function totalsByCurrency(rows:BillingPayment[],status:string){const out=new Map<string,bigint>();for(const p of rows.filter(p=>p.status===status))out.set(p.currency,(out.get(p.currency)??0n)+cents(p.amount));return [...out.entries()].sort(([a],[b])=>a.localeCompare(b))}
