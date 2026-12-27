import {test,expect,type Page} from '@playwright/test'
import type {BillingOrder,BillingInvoice,BillingPayment,RefundRow} from '../src/lib/cashier-model'
const all=['billing.read','billing.manage','billing.refund.request']
type Call={path:string;method:string;body:any;tenant?:string}
async function fixture(page:Page,permissions=all){
 const now='2026-12-27T10:00:00Z'
 const base:BillingOrder={restaurantId:57,orderId:21,orderNumber:'QA-ORDER-21',tableName:'QA-T04',orderSource:'WAITER_POS',status:'SERVED',paymentStatus:'UNPAID',hasInvoice:false,currency:'INR',subtotal:'184.00',discountAmount:'0.00',taxAmount:'9.20',totalAmount:'193.20',createdAt:now,items:[{orderItemId:1,itemName:'Cheese Sandwich',variantName:'Large',quantity:1,unitPrice:'159.00',lineTotal:'184.00',addons:[{addonName:'Extra Cheese',price:'25.00'}]}]}
 const createInvoice=(o:BillingOrder,i:number):BillingInvoice=>({...o,invoiceId:i,invoiceNumber:'INV-QA-'+i,orderStatus:o.status,paymentStatus:o.paymentStatus,status:o.paymentStatus==='PAID'?'PAID':'ISSUED',issuedAt:now,receiptFooter:'Thank you for dining with us.'})
 const paid:BillingOrder={...base,orderId:22,orderNumber:'QA-ORDER-22',tableName:'T-02',status:'COMPLETED',paymentStatus:'PAID',hasInvoice:true}
 const online:BillingOrder={...base,orderId:23,orderNumber:'QA-ORDER-23',tableName:'T-03',hasInvoice:true}
 const historical:BillingOrder={...paid,orderId:24,orderNumber:'QA-ORDER-24',tableName:'T-01'}
 const p:BillingPayment={restaurantId:57,paymentId:41,orderId:22,invoiceId:51,orderNumber:paid.orderNumber,method:'CASH',provider:'MANUAL',amount:'193.20',currency:'INR',status:'SUCCEEDED',createdAt:now,events:[{eventId:1,providerEventId:'receipt-event',eventType:'MANUAL_SETTLEMENT',processedAt:now}]}
 const pend:BillingPayment={...p,paymentId:42,orderId:23,invoiceId:52,orderNumber:online.orderNumber,method:'ONLINE',provider:'RAZORPAY',providerOrderId:'pord_fixture',status:'PENDING',events:[]}
 const other:BillingPayment={...p,paymentId:43,orderId:24,invoiceId:53,orderNumber:historical.orderNumber,currency:'USD',amount:'12.25',method:'CARD'}
 const orders=[base,paid,online,historical],payments=[p,pend,other],invoices=new Map<number,BillingInvoice>([[22,createInvoice(paid,51)],[23,createInvoice(online,52)],[24,{...createInvoice(historical,53),currency:null}]]),requests:RefundRow[]=[],calls:Call[]=[]
 let role='CASHIER',currentPermissions=permissions,foreign=false,wrongInvoice=false,failWrite=false,nextPayment=60
 await page.route('**/api/v1/**',async route=>{
  const r=route.request(),url=new URL(r.url()),path=url.pathname.slice('/api/v1'.length)+url.search,method=r.method(),tenant=r.headers()['x-restaurant-id'],body=r.postDataJSON()
  calls.push({path,method,body,tenant});const reply=(json:object,status=200)=>route.fulfill({status,json})
  if(path==='/auth/login')return reply({accessToken:'cashier-testing-token',user:{name:'QA Cashier'},memberships:[{restaurantId:57,restaurantName:'RestroCloud QA',status:'ACTIVE',role:'CASHIER'},{restaurantId:58,restaurantName:'Other restaurant',status:'ACTIVE',role:'CASHIER'}]})
  if(!['57','58'].includes(tenant??'')||r.headers().authorization!=='Bearer cashier-testing-token')return reply({error:{message:'Tenant denied'}},403)
  if(path==='/restaurants/current')return reply({restaurant:{restaurantId:Number(tenant),restaurantName:tenant==='57'?'RestroCloud QA':'Other restaurant',currency:'INR'},tenantContext:{restaurantId:Number(tenant),role,permissions:currentPermissions}})
  if(tenant==='58'){if(path==='/billing/orders')return reply({orders:[]});if(path==='/payments')return reply({payments:[]});if(path==='/billing/refund-requests')return reply({requests:[],canRequest:false,canApprove:false,actorId:8});return reply({error:{message:'Other tenant denied'}},403)}
  if(path==='/billing/orders')return reply({orders:foreign?[{...base,restaurantId:99}]:orders})
  if(path.startsWith('/payments?orderId='))return reply({payments:payments.filter(p=>String(p.orderId)===url.searchParams.get('orderId'))})
  if(path==='/payments')return reply({payments})
  if(path==='/billing/refund-requests')return reply({requests,canRequest:currentPermissions.includes('billing.refund.request'),canApprove:false,actorId:8})
  const inv=path.match(/^\/billing\/orders\/(\d+)\/invoice$/)
  if(inv){const o=orders.find(o=>o.orderId===Number(inv[1]));if(!o)return reply({error:{message:'Order not found'}},404)
   if(method==='GET'){const i=invoices.get(Number(o.orderId));return i?reply({invoice:wrongInvoice?{...i,orderId:999}:i}):reply({error:{message:'Invoice not found'}},404)}
   if(method==='POST'){if(body.discountAmount||body.discountPercent){o.discountAmount=body.discountAmount??(Number(o.subtotal)*Number(body.discountPercent)/100).toFixed(2);o.taxAmount=((Number(o.subtotal)-Number(o.discountAmount))*.05).toFixed(2);o.totalAmount=(Number(o.subtotal)-Number(o.discountAmount)+Number(o.taxAmount)).toFixed(2)}
    o.hasInvoice=true;const i=createInvoice(o,invoices.get(Number(o.orderId))?.invoiceId as number??50);invoices.set(Number(o.orderId),i);return reply({invoice:i})}
  }
  if(path==='/payments/create'&&method==='POST'){
   const o=orders.find(o=>o.orderId===body.orderId),i=invoices.get(body.orderId)
   if(!o||!i||i.totalAmount!==body.amount||o.paymentStatus!=='UNPAID')return reply({error:{message:'Payment rejected'}},409)
   if(failWrite){failWrite=false;return reply({error:{message:'Uncertain network response'}},503)}
   const payment:BillingPayment={...p,paymentId:nextPayment++,orderId:o.orderId,invoiceId:i.invoiceId,orderNumber:o.orderNumber,amount:i.totalAmount,currency:i.currency!,method:body.method,provider:body.method==='ONLINE'?'RAZORPAY':'MANUAL',status:body.method==='ONLINE'?'PENDING':'SUCCEEDED',events:[]}
   payments.push(payment);if(payment.status==='SUCCEEDED'){o.paymentStatus='PAID';o.status='COMPLETED';i.status='PAID';i.paymentStatus='PAID';i.orderStatus='COMPLETED'};return reply({payment,invoice:i,order:o})
  }
  if(path==='/payments/verify'&&method==='POST'){const p=payments.find(p=>p.paymentId===body.paymentId);if(!p)return reply({error:{message:'Not found'}},404);return reply({payment:p,providerEventStatus:'DUPLICATE'})}
  const rp=path.match(/^\/payments\/(\d+)\/refund-requests$/)
  if(rp&&method==='POST'){const q:RefundRow={paymentId:Number(rp[1]),requestId:71,requestedBy:8,status:'PENDING',reason:body.reason,requestedAt:now};requests.push(q);return reply({request:q})}
  const pp=path.match(/^\/payments\/(\d+)$/);if(pp){const p=payments.find(p=>p.paymentId===Number(pp[1]));return p?reply({payment:p}):reply({error:{message:'Not found'}},404)}
  return reply({error:{message:'Unexpected route '+path}},404)
 })
 await page.goto('/modern/#team');await page.getByLabel('Email').fill('cashier@example.test');await page.getByLabel('Password').fill('fixture-password');await page.getByRole('button',{name:'Sign in',exact:true}).click();await expect(page.getByRole('heading',{name:'Checkout queue',exact:true})).toBeVisible()
 return {calls,base,paid,online,payments,invoices,requests,fail:()=>failWrite=true,foreign:()=>foreign=true,wrong:()=>wrongInvoice=true,revoke:()=>currentPermissions=['billing.read'],changeRole:()=>role='WAITER'}
}
const nav=(page:Page)=>page.getByRole('navigation',{name:'Cashier navigation'})
const writes=(f:Awaited<ReturnType<typeof fixture>>)=>f.calls.filter(c=>c.method!=='GET'&&c.path!=='/auth/login')
async function select(page:Page,number='QA-ORDER-21'){await page.locator('article').filter({hasText:number}).getByRole('button',{name:'Select order'}).click()}
const confirm=(page:Page)=>page.getByRole('dialog').getByRole('button',{name:'Confirm',exact:true})
async function issue(page:Page){await select(page);await page.getByRole('button',{name:'Review invoice issuance'}).click();await confirm(page).click();await expect(page.getByRole('heading',{name:'INV-QA-50',exact:true})).toBeVisible()}
test('cashier dedicated checkout, tenant and actual billing totals with no owner console',async({page})=>{
 const f=await fixture(page);await expect(page.getByText('QA-ORDER-21',{exact:true})).toBeVisible();await select(page)
 if(process.env.CASHIER_QA_SCREENSHOT)await page.screenshot({path:process.env.CASHIER_QA_SCREENSHOT,fullPage:true})
 await expect(page.getByText('1 × Cheese Sandwich',{exact:true})).toBeVisible();await expect(page.getByText('+ Extra Cheese',{exact:true})).toBeVisible()
 await expect(page.getByText('Owner workspace',{exact:true})).toHaveCount(0)
 expect(f.calls.every(c=>c.path==='/auth/login'||c.path==='/restaurants/current'||c.path.startsWith('/billing/')||c.path.startsWith('/payments'))).toBe(true)
 await page.getByLabel('Search billing orders').fill('T-03');await expect(page.locator('article').filter({hasText:'QA-ORDER-21'})).toHaveCount(0);await expect(page.locator('article').filter({hasText:'QA-ORDER-23'})).toBeVisible()
})
test('issue invoice with fixed discount and record exact full confirmed cash payment',async({page})=>{
 const f=await fixture(page);await select(page)
 await page.getByLabel('Discount type').selectOption('amount');await page.getByLabel('Discount amount').fill('10')
 await page.getByRole('button',{name:'Review invoice issuance'}).click();expect(writes(f)).toHaveLength(0);await confirm(page).click()
 await expect(page.getByRole('heading',{name:'INV-QA-50',exact:true})).toBeVisible()
 await page.getByRole('button',{name:/Review payment/}).click();await expect(confirm(page)).toBeDisabled()
 await page.getByRole('checkbox',{name:/I confirm the full amount/}).check();await confirm(page).click();await expect(page.getByRole('status').filter({hasText:'Payment #60 · SUCCEEDED'})).toBeVisible()
 expect(writes(f).map(c=>[c.path,c.method,c.body,c.tenant])).toEqual([['/billing/orders/21/invoice','POST',{discountAmount:'10.00'},'57'],['/payments/create','POST',{orderId:21,method:'CASH',amount:'182.70'},'57']])
 await expect(page.getByRole('button',{name:/Review payment/})).toHaveCount(0)
})
test('invalid discount blocked and percentage update uses server totals',async({page})=>{
 const f=await fixture(page);await select(page);await page.getByLabel('Discount type').selectOption('percent');await page.getByLabel('Discount percent').fill('101');await page.getByRole('button',{name:'Review invoice issuance'}).click();await expect(page.getByRole('alert').filter({hasText:'0–100'})).toBeVisible();expect(writes(f)).toHaveLength(0)
 await page.getByLabel('Discount percent').fill('10');await page.getByRole('button',{name:'Review invoice issuance'}).click();await confirm(page).click();await expect(page.getByRole('heading',{name:'INV-QA-50'})).toBeVisible()
 expect(writes(f)[0].body).toEqual({discountPercent:'10.00'})
 await page.getByLabel('Discount type').selectOption('amount');await page.getByLabel('Discount amount').fill('0');await page.getByRole('button',{name:'Review discount update'}).click();await confirm(page).click();await expect(page.getByRole('status').filter({hasText:'Server invoice INV-QA-50'})).toBeVisible();expect(writes(f)[1].body).toEqual({discountAmount:'0.00'})
})
test('online attempt remains pending and prevents another collection',async({page})=>{
 const f=await fixture(page);await issue(page);await page.getByRole('button',{name:'Online attempt',exact:true}).click();await page.getByRole('button',{name:/Review online attempt/}).click();await expect(page.getByRole('dialog').getByText(/does not charge the customer/)).toBeVisible();await confirm(page).click()
 await expect(page.getByRole('status').filter({hasText:/PENDING.*not paid/})).toBeVisible()
 expect(writes(f).at(-1)?.body).toEqual({orderId:21,method:'ONLINE',amount:'193.20'})
 await expect(page.getByText(/A pending or settled attempt exists/)).toBeVisible();await expect(page.getByRole('button',{name:/Review payment/})).toHaveCount(0)
})
test('server amount changed after review blocks offline settlement',async({page})=>{
 const f=await fixture(page);await issue(page);await page.getByRole('button',{name:/Review payment/}).click();await page.getByRole('checkbox').check();f.invoices.get(21)!.totalAmount='200.00';await confirm(page).click()
 await expect(page.getByRole('alert').filter({hasText:'Invoice changed since review'})).toBeVisible();expect(writes(f)).toHaveLength(1)
})
test('uncertain payment freezes writes until explicit ledger review',async({page})=>{
 const f=await fixture(page);await issue(page);f.fail();await page.getByRole('button',{name:'UPI',exact:true}).click();await page.getByRole('button',{name:/Review payment/}).click();await page.getByRole('checkbox').check();await confirm(page).click()
 await expect(page.getByRole('alert').filter({hasText:'Billing write held for review'})).toBeVisible();expect(writes(f)).toHaveLength(2);await expect(page.getByRole('button',{name:/Review payment/})).toHaveCount(0)
 await page.getByRole('button',{name:'Review and unlock'}).click();await page.getByRole('dialog').getByRole('checkbox').check();await page.getByRole('button',{name:'Refresh and unlock'}).click()
 await expect(page.getByRole('status').filter({hasText:'Billing registers refreshed'})).toBeVisible();expect(writes(f)).toHaveLength(2)
})
test('signed provider event preserved raw, not fabricated or stored',async({page})=>{
 const f=await fixture(page);await nav(page).getByRole('button',{name:'Payment history'}).click();await page.getByRole('button',{name:'Verify event'}).click()
 const raw='  {"eventId":"fixture-only"}  ';await page.getByLabel('Original signed event JSON').fill(raw);await page.getByLabel('Provider event signature').fill('fixture-test-signature');await confirm(page).click();await expect(page.getByRole('status').filter({hasText:'DUPLICATE'})).toBeVisible()
 expect(writes(f)[0].body).toEqual({paymentId:42,providerEvent:raw,signature:'fixture-test-signature'})
 expect(await page.evaluate(()=>JSON.stringify({...localStorage,...sessionStorage}))).not.toContain('fixture-test-signature')
})
test('refund request only for settled offline ledger, no approval or duplicate',async({page})=>{
 const f=await fixture(page);await nav(page).getByRole('button',{name:'Refund requests'}).click();await expect(page.getByRole('button',{name:'Request refund',exact:true})).toHaveCount(2)
 await page.locator('div.rounded-xl.border.p-3').filter({hasText:'QA-ORDER-22'}).getByRole('button',{name:'Request refund'}).click();await page.getByLabel('Refund reason').fill('QA refund request');await confirm(page).click()
 await expect(page.getByRole('status').filter({hasText:'Refund request #71 · PENDING'})).toBeVisible();expect(writes(f)[0].body).toEqual({reason:'QA refund request'});expect(writes(f)[0].path).toBe('/payments/41/refund-requests')
 await expect(page.getByRole('button',{name:'Request refund',exact:true})).toHaveCount(1);await expect(page.getByRole('button',{name:/Approve/})).toHaveCount(0)
})
test('receipt matches selected payment, prints only fresh verified invoice',async({page})=>{
 await fixture(page);await page.evaluate(()=>{window.print=()=>{(window as any).printedInvoice=document.querySelector('.cashier-print-sheet')?.textContent;window.dispatchEvent(new Event('afterprint'))}})
 await nav(page).getByRole('button',{name:'Payment history'}).click();await page.getByRole('row').filter({hasText:'QA-ORDER-22'}).getByRole('button',{name:'View invoice'}).click();await expect(page.getByRole('dialog').getByRole('heading',{name:'INV-QA-51',exact:true})).toBeVisible()
 await page.getByRole('dialog').getByRole('button',{name:'Print receipt'}).click();await expect.poll(()=>page.evaluate(()=>(window as any).printedInvoice)).toContain('INV-QA-51')
 await page.getByRole('button',{name:'Close dialog'}).click();await page.getByRole('row').filter({hasText:'QA-ORDER-24'}).getByRole('button',{name:'View invoice'}).click();await expect(page.getByRole('dialog').getByText(/Historical invoice currency is unavailable/)).toBeVisible()
})
test('mismatched invoice or foreign billing data fails closed',async({page})=>{
 const f=await fixture(page);await nav(page).getByRole('button',{name:'Payment history'}).click();f.wrong();await page.getByRole('row').filter({hasText:'QA-ORDER-22'}).getByRole('button',{name:'View invoice'}).click()
 await expect(page.getByRole('dialog').getByRole('alert')).toContainText('Invoice does not match');await expect(page.getByRole('button',{name:'Print receipt'})).toHaveCount(0);await page.getByRole('button',{name:'Close dialog'}).click()
 f.foreign();await page.getByRole('button',{name:'Refresh billing'}).click();await expect(page.getByRole('alert').filter({hasText:'different restaurant'})).toBeVisible();await expect(page.getByRole('row').filter({hasText:'QA-ORDER-22'})).toHaveCount(0);expect(writes(f)).toHaveLength(0)
})
test('refund and payment controls absent without permission; role change blocks write',async({page})=>{
 const f=await fixture(page,['billing.read']);await select(page);await expect(page.getByRole('button',{name:'Review invoice issuance'})).toHaveCount(0)
 await nav(page).getByRole('button',{name:'Refund requests'}).click();await expect(page.getByText('You do not have refund request permission.')).toBeVisible();expect(writes(f)).toHaveLength(0)
})
test('role changed during review blocks mutation',async({page})=>{
 const f=await fixture(page);await select(page);await page.getByRole('button',{name:'Review invoice issuance'}).click();f.changeRole();await confirm(page).click()
 await expect(page.getByRole('alert').filter({hasText:'Billing access unavailable'})).toBeVisible();expect(writes(f)).toHaveLength(0)
})
test('billing overview separates currencies, mobile layout, tenant switch and memory only auth',async({page})=>{
 await fixture(page);await nav(page).getByRole('button',{name:'Billing overview'}).click();await expect(page.getByRole('img',{name:'Collected payment method distribution'})).toBeVisible();await expect(page.getByText('USD 12.25',{exact:true}).first()).toBeVisible();await page.getByRole('button',{name:'Reset layout'}).click()
 await page.setViewportSize({width:390,height:844});await expect.poll(()=>page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth)).toBe(true)
 await page.getByRole('button',{name:'Open cashier navigation'}).click();await page.getByRole('dialog').getByRole('button',{name:'Checkout queue'}).click();await page.getByLabel('Restaurant workspace').selectOption('58');await expect(page.getByText('No matching records.')).toBeVisible();await expect(page.getByText('QA-ORDER-21',{exact:true})).toHaveCount(0)
 expect(await page.evaluate(()=>JSON.stringify({...localStorage,...sessionStorage}))).not.toContain('cashier-testing-token')
})

for(const method of ['CARD','UPI'] as const)test('confirmed '+method+' records the exact invoice amount',async({page})=>{
 const f=await fixture(page);await issue(page);await page.getByRole('button',{name:method,exact:true}).click();await page.getByRole('button',{name:/Review payment/}).click();await page.getByRole('checkbox').check();await confirm(page).click()
 await expect(page.getByRole('status').filter({hasText:'Payment #60 · SUCCEEDED'})).toBeVisible()
 expect(writes(f).at(-1)?.body).toEqual({orderId:21,method,amount:'193.20'})
})
test('historical refund with unverified invoice currency blocks the write',async({page})=>{
 const f=await fixture(page);await nav(page).getByRole('button',{name:'Refund requests'}).click()
 await page.locator('div.rounded-xl.border.p-3').filter({hasText:'QA-ORDER-24'}).getByRole('button',{name:'Request refund'}).click();await page.getByLabel('Refund reason').fill('QA historical refund');await confirm(page).click()
 await expect(page.getByRole('alert').filter({hasText:'Refund requires a matching paid order'})).toBeVisible();expect(writes(f)).toHaveLength(0)
})
