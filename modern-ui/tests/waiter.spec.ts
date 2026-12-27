import {test,expect,type Page} from '@playwright/test'
const allPermissions=['menu.read','tables.read','tables.manage','orders.read','orders.create','orders.serve']
type Call={path:string;method:string;tenant?:string;body:any}
async function fixture(page:Page,permissions=allPermissions){
 const calls:Call[]=[]
 const table={tableId:4,restaurantId:57,tableName:'QA-T04',capacity:6,status:'AVAILABLE',openSessionCount:0,activeOrderCount:1,readyOrderCount:1}
 const order={orderId:22,restaurantId:57,tableId:4,tableName:'QA-T04',orderNumber:'ORD-QA-22',orderSource:'CUSTOMER_QR',status:'READY',paymentStatus:'UNPAID',totalAmount:'193.20',subtotal:'184.00',taxAmount:'9.20',currency:'INR',items:[{orderItemId:1,itemName:'QA Sandwich',variantName:'Large',quantity:1,unitPrice:'159.00',lineTotal:'184.00',addons:[{addonName:'Extra Cheese',price:'25.00'}]}],statusHistory:[{historyId:1,newStatus:'READY',createdAt:'2026-12-27T10:00:00Z'}]}
 const categories=[{categoryId:8,name:'QA',isActive:true,items:[{itemId:10,name:'QA Sandwich',categoryId:8,price:'129.00',dietaryLabel:'VEG',availabilityStatus:'AVAILABLE',variants:[{variantId:41,name:'Large',priceDelta:'30.00',isActive:true}],addOns:[{addonId:51,name:'Extra Cheese',price:'25.00',isActive:true}]},{itemId:11,name:'Samosa',categoryId:8,price:'30.00',dietaryLabel:'VEG',availabilityStatus:'AVAILABLE'}]}]
 let socket:((msg:string)=>void)|undefined,failOrder=false
 await page.routeWebSocket('**/ws/waiter?**',ws=>{socket=msg=>ws.send(msg)})
 await page.route('**/api/v1/**',async r=>{
  const req=r.request(),url=new URL(req.url()),path=url.pathname.slice('/api/v1'.length)+url.search,method=req.method(),tenant=req.headers()['x-restaurant-id']
  const response=(json:object,status=200)=>r.fulfill({status,json})
  const body=req.postDataJSON();calls.push({path,method,tenant,body})
  if(path==='/auth/login')return response({accessToken:'waiter-test-token',user:{name:'QA Waiter'},memberships:[{restaurantId:57,restaurantName:'QA restaurant',status:'ACTIVE',role:'WAITER'}]})
  if(tenant!=='57'||req.headers().authorization!=='Bearer waiter-test-token')return response({error:{message:'Tenant denied'}},403)
  if(path==='/restaurants/current')return response({restaurant:{restaurantId:57,restaurantName:'QA restaurant',currency:'INR'},tenantContext:{restaurantId:57,role:'WAITER',permissions}})
  if(path==='/waiter/dashboard')return response({restaurantId:57,tables:[table],activeOrders:[order],readyOrders:order.status==='READY'?[order]:[],servedOrders:order.status==='SERVED'?[order]:[]})
  if(path==='/menu')return response({categories})
  if(path==='/waiter/orders?active=false')return response({orders:[order]})
  if(path==='/orders/22')return response({order})
  if(path==='/waiter/tables/4/status'&&method==='PATCH'){table.status=body.status;return response({table})}
  if(path==='/tables/4/sessions'&&method==='POST'){table.status='OCCUPIED';table.openSessionCount=1;return response({session:{sessionId:70,restaurantId:57,tableId:4,tableName:'QA-T04',status:'OPEN'},sessionToken:'do-not-persist'},201)}
  if(path==='/sessions/70/close'&&method==='POST'){table.status='AVAILABLE';table.openSessionCount=0;return response({session:{sessionId:70,restaurantId:57,tableId:4,tableName:'QA-T04',status:'CLOSED'}})}
  if(path==='/waiter/orders/22/serve'&&method==='POST'){order.status='SERVED';return response({order})}
  if(path==='/orders'&&method==='POST'){
   if(failOrder){failOrder=false;return response({error:{message:'Simulated uncertain response'}},503)}
   return response({order:{...order,orderId:23,orderNumber:'ORD-QA-23',orderSource:'WAITER_POS',status:'PLACED'}},201)
  }
  return response({error:{message:'Unexpected fixture route '+path}},404)
 })
 await page.goto('/modern/#team')
 await page.getByLabel('Email').fill('waiter@example.test');await page.getByLabel('Password').fill('fixture-password')
 await page.getByRole('button',{name:'Sign in',exact:true}).click()
 await expect(page.getByRole('heading',{name:'Service overview',exact:true})).toBeVisible()
 return {calls,table,order,emit:(data:object)=>socket?.(JSON.stringify(data)),failNext:()=>{failOrder=true}}
}
const nav=(page:Page)=>page.getByRole('navigation',{name:'Waiter navigation'})
const confirm=(page:Page)=>page.getByRole('dialog').getByRole('button',{name:'Confirm',exact:true}).click()
async function compose(page:Page,multiple=false){
 await nav(page).getByRole('button',{name:'New order',exact:true}).click()
 await page.getByRole('button',{name:'Add QA Sandwich',exact:true}).click()
 const dialog=page.getByRole('dialog')
 await dialog.getByLabel('Variant').selectOption('41')
 await dialog.getByLabel('Extra Cheese').check()
 await dialog.getByLabel('Item notes').fill('No onions')
 await dialog.getByRole('button',{name:/Add to order/}).click()
 await page.getByLabel('Order table').selectOption('4')
 await expect(page.getByText('₹184.00',{exact:true}).last()).toBeVisible()
 if(multiple){await page.getByRole('button',{name:'Add Samosa',exact:true}).click();await page.getByRole('dialog').getByLabel('Quantity').fill('2');await page.getByRole('dialog').getByRole('button',{name:/Add to order/}).click();await expect(page.getByText('₹244.00',{exact:true})).toBeVisible()}
 await page.getByRole('button',{name:'Review and place order'}).click()
}
test('waiter role mounts only service navigation, chart and dashboard',async({page})=>{
 const f=await fixture(page)
 await expect(page.getByRole('img',{name:'Active order status distribution'})).toBeVisible()
 if(process.env.WAITER_QA_SCREENSHOT)await page.screenshot({path:process.env.WAITER_QA_SCREENSHOT,fullPage:true})
 await expect(nav(page).getByRole('button',{name:'Dining floor'})).toBeVisible()
 await expect(page.getByText('Owner workspace',{exact:true})).toHaveCount(0)
 await expect(page.getByRole('link',{name:/Legacy Owner/})).toHaveCount(0)
 expect(f.calls.some(c=>c.path==='/employees'||c.path==='/subscriptions/current')).toBe(false)
 await page.getByRole('button',{name:'Reset layout'}).click()
 await expect(page.getByRole('button',{name:'Reorder status widget'})).toBeVisible()
 await page.keyboard.press('Control+k')
 await page.getByLabel('Search service pages').fill('Dining')
 await page.getByRole('dialog').getByRole('button',{name:'Dining floor'}).click()
 await expect(page.getByRole('heading',{name:'Dining floor',exact:true})).toBeVisible()
})
test('multi-line cart modifier price and exact server order payload',async({page})=>{
 const f=await fixture(page);await compose(page,true);await confirm(page)
 await expect(page.getByText(/Created ORD-QA-23/)).toBeVisible()
 const writes=f.calls.filter(c=>c.path==='/orders'&&c.method==='POST')
 expect(writes).toHaveLength(1)
 expect(writes[0].tenant).toBe('57')
 expect(writes[0].body).toEqual({orderSource:'WAITER_POS',idempotencyKey:expect.any(String),tableId:4,items:[{itemId:10,variantId:41,addonIds:[51],quantity:1,notes:'No onions'},{itemId:11,addonIds:[],quantity:2}]})
})
test('uncertain create retains frozen payload and retries same key only when confirmed',async({page})=>{
 const f=await fixture(page);f.failNext();await compose(page);await confirm(page)
 await expect(page.getByRole('alert').filter({hasText:'Simulated uncertain response'})).toBeVisible()
 expect(f.calls.filter(c=>c.path==='/orders'&&c.method==='POST')).toHaveLength(1)
 await confirm(page)
 await expect(page.getByText(/Created ORD-QA-23/)).toBeVisible()
 const writes=f.calls.filter(c=>c.path==='/orders'&&c.method==='POST')
 expect(writes).toHaveLength(2);expect(writes[0].body).toEqual(writes[1].body)
})
test('waiter table status and session open/close with server IDs',async({page})=>{
 const f=await fixture(page)
 await nav(page).getByRole('button',{name:'Dining floor'}).click()
 await page.getByLabel('Status for QA-T04').selectOption('RESERVED');await confirm(page)
 await expect(page.getByLabel('Status for QA-T04')).toHaveValue('RESERVED')
 await page.getByRole('button',{name:'Open session',exact:true}).click();await confirm(page)
 await expect(page.getByRole('button',{name:'Close session',exact:true})).toBeVisible()
 await page.getByRole('button',{name:'Close session',exact:true}).click();await confirm(page)
 await expect(page.getByText('Session #70 closed by the server.')).toBeVisible()
 expect(f.calls.filter(c=>c.method!=='GET'&&c.path!=='/auth/login').map(c=>[c.path,c.method,c.body])).toEqual([['/waiter/tables/4/status','PATCH',{status:'RESERVED'}],['/tables/4/sessions','POST',{}],['/sessions/70/close','POST',{}]])
})
test('ready queue details and serve endpoint; unpaid completion hidden',async({page})=>{
 const f=await fixture(page)
 await nav(page).getByRole('button',{name:/Ready for pickup/}).click()
 await page.getByRole('button',{name:'View order',exact:true}).click()
 await expect(page.getByRole('dialog').getByText('Large',{exact:true})).toBeVisible()
 await page.getByRole('dialog').getByRole('button',{name:'Close dialog'}).click()
 await page.getByRole('button',{name:'Mark served',exact:true}).click();await confirm(page)
 await expect(page.getByText('ORD-QA-22 marked served.')).toBeVisible()
 expect(f.calls.some(c=>c.path==='/waiter/orders/22/serve'&&c.method==='POST')).toBe(true)
 await nav(page).getByRole('button',{name:'Active orders'}).click()
 await expect(page.getByRole('button',{name:'Complete',exact:true})).toHaveCount(0)
})
test('missing permissions hide table mutation and order creation/serving',async({page})=>{
 const f=await fixture(page,['menu.read','tables.read','orders.read'])
 await expect(nav(page).getByRole('button',{name:'New order',exact:true})).toHaveCount(0)
 await nav(page).getByRole('button',{name:'Dining floor'}).click()
 await expect(page.getByLabel('Status for QA-T04')).toHaveCount(0)
 await expect(page.getByRole('button',{name:'Open session'})).toHaveCount(0)
 await nav(page).getByRole('button',{name:/Ready for pickup/}).click()
 await expect(page.getByRole('button',{name:'Mark served'})).toHaveCount(0)
 expect(f.calls.filter(c=>c.method!=='GET'&&c.path!=='/auth/login')).toHaveLength(0)
})
test('websocket notifications refresh authorized REST and ignore foreign tenant',async({page})=>{
 const f=await fixture(page)
 await expect(page.getByRole('status').filter({hasText:'Live'})).toBeVisible()
 await page.waitForTimeout(600)
 const before=f.calls.filter(c=>c.path==='/waiter/dashboard').length
 f.emit({type:'ORDER_READY',restaurantId:99,orderId:999})
 await page.waitForTimeout(700)
 expect(f.calls.filter(c=>c.path==='/waiter/dashboard')).toHaveLength(before)
 f.emit({type:'ORDER_READY',restaurantId:57,orderId:22})
 await expect.poll(()=>f.calls.filter(c=>c.path==='/waiter/dashboard').length).toBeGreaterThan(before)
})
test('mobile waiter layout, search and memory-only authentication',async({page})=>{
 await page.setViewportSize({width:390,height:844})
 await fixture(page)
 await page.getByRole('button',{name:'Open waiter navigation'}).click()
 await page.getByRole('dialog').getByRole('button',{name:'Dining floor'}).click()
 await expect(page.getByRole('heading',{name:'Dining floor',exact:true})).toBeVisible()
 await expect.poll(()=>page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth)).toBe(true)
 const stored=await page.evaluate(()=>JSON.stringify({...localStorage,...sessionStorage}))
 expect(stored).not.toContain('waiter-test-token')
 await page.getByRole('button',{name:'Sign out',exact:true}).last().click()
 await expect(page.getByRole('button',{name:'Sign in',exact:true})).toBeVisible()
})
