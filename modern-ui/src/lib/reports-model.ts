// Existing ReportsController / ReportService / ReportRepository contract. No invented metrics.
export type Range={from:string;to:string}
export type Granularity='daily'|'weekly'|'monthly'
export type ReportPage='overview'|'sales'|'products'|'categories'|'payments'|'orders'|'inventory'
type Scoped={range:Range;currency:string}
export type Bucket={period:string;orderCount:number;paidOrderCount:number;subtotal:string;taxAmount:string;discountAmount:string;grossRevenue:string;paidRevenue:string;averageOrderValue:string}
export type Sales=Scoped&{granularity:Granularity;totalOrders:number;paidOrders:number;totalSubtotal:string;totalTax:string;totalDiscount:string;totalRevenue:string;totalPaidRevenue:string;averageOrderValue:string;buckets:Bucket[]}
export type Product={itemId:number;itemName:string;categoryName:string;unitsSold:number;orderCount:number;revenue:string}
export type CategoryRow={categoryId:number;categoryName:string;itemCount:number;unitsSold:number;revenue:string}
export type PaymentRow={method:string;status:string;transactionCount:number;totalAmount:string}
export type Payments=Scoped&{succeededCount:number;pendingCount:number;failedCount:number;refundedCount:number;succeededAmount:string;refundedAmount:string;netCollectedAmount:string;breakdown:PaymentRow[]}
export type Cancelled={orderId:number;orderNumber:string;orderSource:string;totalAmount:string;reason:string|null;createdAt:string}
export type Orders=Scoped&{totalOrders:number;activeOrders:number;completedOrders:number;cancelledOrders:number;nonCancelledRevenue:string;averageOrderValue:string;cancelledAmount:string;recentCancelled:Cancelled[]}
export type StockRow={ingredientId:number;ingredientName:string;unit:string;currentQuantity:string;lowStockThreshold:string;isLowStock:boolean;purchasedQuantity:string;orderDeductedQuantity:string;cancelRestoredQuantity:string;netConsumedQuantity:string;wastageQuantity:string;manualAdjustmentQuantity:string}
export type Inventory={range:Range;activeIngredients:number;lowStockCount:number;items:StockRow[]}
export type Overview=Scoped&{orders:Orders;payments:Payments;sales:Bucket[];topItems:Product[];categories:CategoryRow[];inventory:Inventory}
export type ReportMap={overview:Overview;sales:Sales;products:Scoped&{items:Product[]};categories:Scoped&{categories:CategoryRow[]};payments:Payments;orders:Orders;inventory:Inventory}
export type ReportData=ReportMap[ReportPage]
export type Filters=Range&{granularity:Granularity;limit:number}
export const currencyNotice='Server currency label is the current restaurant currency. Historical amounts are not separated by currency or converted; mixed-currency totals are not audited or FX-adjusted.'
export const netNotice='Collected amount is the backend netCollectedAmount (current SUCCEEDED payments only); refunded rows are separate. Do not subtract refunds again.'
export const dateNotice='Inclusive server calendar dates (UTC convention); orders and payments use creation date and current status, not settlement or cancellation date.'
const day=86400000
export function validDate(s:string){if(!/^(20\d\d|2100)-\d\d-\d\d$/.test(s))return false;const d=new Date(s+'T00:00:00Z');return Number.isFinite(d.getTime())&&d.toISOString().slice(0,10)===s}
export function validateRange(r:Range){if(!validDate(r.from)||!validDate(r.to))throw Error('Enter valid calendar dates from 2000 to 2100.');if(r.from>r.to)throw Error('From date must not be after To date.');if((Date.parse(r.to)-Date.parse(r.from))/day>366)throw Error('Date range must not exceed 366 days difference.');return {from:r.from,to:r.to}}
export function preset(days:number,now=new Date()):Range{const to=now.toISOString().slice(0,10);const from=new Date(Date.parse(to)-(days-1)*day).toISOString().slice(0,10);return {from,to}}
export function monthToDate(now=new Date()):Range{const to=now.toISOString().slice(0,10);return {from:to.slice(0,7)+'-01',to}}
export function reportPath(page:ReportPage,f:Filters){validateRange(f);if(!['daily','weekly','monthly'].includes(f.granularity)||!Number.isInteger(f.limit)||f.limit<1||f.limit>50)throw Error('Invalid report filter.');const p=new URLSearchParams({from:f.from,to:f.to});if(page==='sales'||page==='overview')p.set('granularity',f.granularity);if(page==='products'||page==='overview')p.set('limit',String(f.limit));return '/reports/'+(page==='products'?'top-items':page)+'?'+p.toString()}
function obj(x:unknown){if(!x||typeof x!=='object'||Array.isArray(x))throw Error('Invalid report response.');return x as Record<string,unknown>}
function str(x:unknown){if(typeof x!=='string')throw Error('Incomplete report text.');return x}
function count(x:unknown){if(typeof x!=='number'||!Number.isSafeInteger(x)||x<0)throw Error('Invalid report count.');return x}
function positiveId(x:unknown){if(count(x)===0)throw Error('Invalid report ID.');return x as number}
export function decimalValue(x:unknown,scale=2){if(typeof x!=='string'||!new RegExp('^-?\\d{1,18}(?:\\.\\d{1,'+scale+'})?$').test(x))throw Error('Invalid report decimal.');const neg=x.startsWith('-'),[w,f='']=x.replace('-','').split('.');return (neg?-1n:1n)*(BigInt(w)*10n**BigInt(scale)+BigInt(f.padEnd(scale,'0')))}
export function formatAmount(x:string,currency?:string,scale=2){const n=decimalValue(x,scale),v=n<0n?-n:n,b=10n**BigInt(scale);const val=(n<0n?'−':'')+(v/b).toLocaleString(currency==='INR'?'en-IN':'en-US')+'.'+(v%b).toString().padStart(scale,'0');return currency==='INR'?'₹'+val:currency?currency+' '+val:val}
function validateFields(x:Record<string,unknown>,nums:string[],decimals:string[],texts:string[]=[],scale=2){nums.forEach(k=>count(x[k]));decimals.forEach(k=>decimalValue(x[k],scale));texts.forEach(k=>str(x[k]))}
function range(x:unknown,f:Range){const o=obj(x);if(o.from!==f.from||o.to!==f.to)throw Error('Report range does not match the requested dates.');return validateRange({from:str(o.from),to:str(o.to)})}
function currency(x:unknown){const s=str(x);if(!/^[A-Z]{3}$/.test(s))throw Error('Invalid report currency.');return s}
function scope(x:Record<string,unknown>,f:Range,c?:string){range(x.range,f);const cur=currency(x.currency);if(c&&cur!==c)throw Error('Report currency mismatch.');return cur}
function rows<T>(x:unknown,fn:(x:unknown)=>T,key:(r:T)=>string|number){if(!Array.isArray(x))throw Error('Missing report rows.');const a=x.map(fn);if(new Set(a.map(key)).size!==a.length)throw Error('Duplicate report rows.');return a}
function bucket(x:unknown,f:Filters){const a=obj(x);validateFields(a,['orderCount','paidOrderCount'],['subtotal','taxAmount','discountAmount','grossRevenue','paidRevenue','averageOrderValue'],['period']);const s=str(a.period);if(f.granularity==='monthly'){if(!/^\d{4}-\d{2}$/.test(s)||!validDate(s+'-01')||s<f.from.slice(0,7)||s>f.to.slice(0,7))throw Error('Invalid monthly report period.')}else {if(!validDate(s)&&!(f.granularity==='weekly'&&/^1999-12-\d\d$/.test(s)&&Number.isFinite(Date.parse(s))))throw Error('Invalid report period.');const p=Date.parse(s);if(p>Date.parse(f.to)||p+(f.granularity==='weekly'?6:0)*day<Date.parse(f.from)||f.granularity==='weekly'&&new Date(p).getUTCDay()!==1)throw Error('Report period outside requested range.')}return x as Bucket}
function products(x:unknown,f:Filters){const a=rows(x,v=>{const r=obj(v);positiveId(r.itemId);validateFields(r,['unitsSold','orderCount'],['revenue'],['itemName','categoryName']);return v as Product},r=>r.itemId);if(a.length>f.limit)throw Error('Unexpected product count.');return a}
function categories(x:unknown){return rows(x,v=>{const r=obj(v);count(r.categoryId);validateFields(r,['itemCount','unitsSold'],['revenue'],['categoryName']);return v as CategoryRow},r=>r.categoryId)}
function payments(x:unknown,f:Filters,c?:string){const a=obj(x);scope(a,f,c);validateFields(a,['succeededCount','pendingCount','failedCount','refundedCount'],['succeededAmount','refundedAmount','netCollectedAmount']);rows(a.breakdown,v=>{const r=obj(v);validateFields(r,['transactionCount'],['totalAmount'],['method','status']);return v as PaymentRow},r=>r.method+'\0'+r.status);return x as Payments}
function orders(x:unknown,f:Filters,c?:string){const a=obj(x);scope(a,f,c);validateFields(a,['totalOrders','activeOrders','completedOrders','cancelledOrders'],['nonCancelledRevenue','averageOrderValue','cancelledAmount']);const z=rows(a.recentCancelled,v=>{const r=obj(v);positiveId(r.orderId);validateFields(r,[],['totalAmount'],['orderNumber','orderSource','createdAt']);if(r.reason!==null)str(r.reason);return v as Cancelled},r=>r.orderId);if(z.length>50)throw Error('Unexpected cancelled order count.');return x as Orders}
function inventory(x:unknown,f:Filters){const a=obj(x);range(a.range,f);validateFields(a,['activeIngredients','lowStockCount'],[]);rows(a.items,v=>{const r=obj(v);positiveId(r.ingredientId);validateFields(r,[],['currentQuantity','lowStockThreshold','purchasedQuantity','orderDeductedQuantity','cancelRestoredQuantity','netConsumedQuantity','wastageQuantity','manualAdjustmentQuantity'],['ingredientName','unit'],3);if(typeof r.isLowStock!=='boolean')throw Error('Invalid low stock status.');return v as StockRow},r=>r.ingredientId);return x as Inventory}
export function parseReport<P extends ReportPage>(page:P,x:unknown,f:Filters):ReportMap[P]{
 const a=obj(x);if(a.restaurantId!==undefined)throw Error('Unexpected report contract.'); // current response does not expose tenant ID; request authorization binds tenant.
 if(page==='inventory')return inventory(x,f) as ReportMap[P]
 const c=scope(a,f)
 switch(page){
 case 'overview':orders(a.orders,f,c);payments(a.payments,f,c);inventory(a.inventory,f);rows(a.sales,v=>bucket(v,f),r=>r.period);products(a.topItems,f);categories(a.categories);break
 case 'sales':if(a.granularity!==f.granularity)throw Error('Report granularity mismatch.');validateFields(a,['totalOrders','paidOrders'],['totalSubtotal','totalTax','totalDiscount','totalRevenue','totalPaidRevenue','averageOrderValue']);rows(a.buckets,v=>bucket(v,f),r=>r.period);break
 case 'products':products(a.items,f);break
 case 'categories':categories(a.categories);break
 case 'payments':payments(x,f);break
 case 'orders':orders(x,f);break
 }
 return x as ReportMap[P]
}
export type CsvValue=string|number|boolean|null
// Spreadsheet formula protection, including leading whitespace/control characters. Valid numeric decimal cells remain numeric.
export function csvCell(x:CsvValue){let s=x==null?'':String(x);if(/^[\s\u0000-\u001f]*[=+\-@]/.test(s)&&!/^[-]?\d+(?:\.\d+)?$/.test(s)||/^[\t\r\n]/.test(s))s="'"+s;return '"'+s.replace(/"/g,'""')+'"'}
export function csvRows(rows:CsvValue[][]){return '\uFEFF'+rows.map(r=>r.map(csvCell).join(',')).join('\r\n')+'\r\n'}
export function reportCsv(page:ReportPage,d:ReportData,f:Filters,tenant:string){
 const currency='currency' in d?d.currency:'Not applicable'
 const meta:CsvValue[][]=[['Report',page],['Restaurant ID',tenant],['From',f.from],['To',f.to],['Reported currency',currency],['Date basis',dateNotice],['Currency note',page==='inventory'?'Quantities retain original unit; current stock is current, not historical.':currencyNotice],[]]
 const out:CsvValue[][]=[]
 function section(title:string,headers:string[],values:CsvValue[][]){out.push([title],headers,...values,[])}
 const stats=(pairs:CsvValue[][])=>section('Summary',['Metric','Value'],pairs)
 const ord=(o:Orders)=>stats([['Total orders',o.totalOrders],['Active orders',o.activeOrders],['Completed orders',o.completedOrders],['Cancelled orders',o.cancelledOrders],['Non-cancelled revenue',o.nonCancelledRevenue],['Average order value',o.averageOrderValue],['Cancelled amount',o.cancelledAmount]])
 const pay=(p:Payments)=>{stats([['Succeeded count',p.succeededCount],['Pending count',p.pendingCount],['Failed count',p.failedCount],['Refunded count',p.refundedCount],['Succeeded amount',p.succeededAmount],['Refunded amount',p.refundedAmount],['Server net collected',p.netCollectedAmount]]);out.push(['Collected semantics',netNotice])}
 const buckets=(a:Bucket[])=>section('Sales buckets ('+f.granularity+')',['Period','Orders','Paid orders','Subtotal','Tax','Discount','Non-cancelled revenue','Paid-order value','Average order value'],a.map(r=>[r.period,r.orderCount,r.paidOrderCount,r.subtotal,r.taxAmount,r.discountAmount,r.grossRevenue,r.paidRevenue,r.averageOrderValue]))
 const prod=(a:Product[])=>section('Top items (server limit '+f.limit+')',['Item ID','Item','Category','Units sold','Order count','Line revenue'],a.map(r=>[r.itemId,r.itemName,r.categoryName,r.unitsSold,r.orderCount,r.revenue]))
 const cat=(a:CategoryRow[])=>section('Category sales',['Category ID','Category','Distinct items','Units sold','Line revenue'],a.map(r=>[r.categoryId,r.categoryName,r.itemCount,r.unitsSold,r.revenue]))
 const inv=(i:Inventory)=>{stats([['Current active ingredients',i.activeIngredients],['Current low-stock count',i.lowStockCount]]);section('Inventory usage',['Ingredient ID','Ingredient','Unit','Current stock','Threshold','Current low stock','Purchased','Order deducted','Cancellation restored','Net consumed','Wastage','Manual adjustment'],i.items.map(r=>[r.ingredientId,r.ingredientName,r.unit,r.currentQuantity,r.lowStockThreshold,r.isLowStock,r.purchasedQuantity,r.orderDeductedQuantity,r.cancelRestoredQuantity,r.netConsumedQuantity,r.wastageQuantity,r.manualAdjustmentQuantity]))}
 const cancelled=(o:Orders)=>section('Recent cancelled orders (max 50)',['Order ID','Order number','Source','Total amount','Reason','Created at'],o.recentCancelled.map(r=>[r.orderId,r.orderNumber,r.orderSource,r.totalAmount,r.reason,r.createdAt]))
 const breakdown=(p:Payments)=>section('Payments by method/status',['Method','Status','Transactions','Amount'],p.breakdown.map(r=>[r.method,r.status,r.transactionCount,r.totalAmount]))
 switch(page){
 case 'overview':{const x=d as Overview;ord(x.orders);pay(x.payments);buckets(x.sales);prod(x.topItems);cat(x.categories);breakdown(x.payments);cancelled(x.orders);inv(x.inventory);break}
 case 'sales':{const x=d as Sales;stats([['Orders',x.totalOrders],['Paid orders',x.paidOrders],['Subtotal',x.totalSubtotal],['Tax',x.totalTax],['Discount',x.totalDiscount],['Revenue',x.totalRevenue],['Paid order value',x.totalPaidRevenue],['Average order value',x.averageOrderValue]]);buckets(x.buckets);break}
 case 'products':prod((d as ReportMap['products']).items);break
 case 'categories':cat((d as ReportMap['categories']).categories);break
 case 'payments':{const x=d as Payments;pay(x);breakdown(x);break}
 case 'orders':{const x=d as Orders;ord(x);cancelled(x);break}
 case 'inventory':inv(d as Inventory);break
 }
 return csvRows([...meta,...out])
}
