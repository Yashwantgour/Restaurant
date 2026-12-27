import {test,expect,type Page} from '@playwright/test'
import type {Ticket} from '../src/lib/kitchen-model'
const all=['kitchen.read','kitchen.update']
type Call={path:string;method:string;body:any;tenant?:string}
async function fixture(page:Page,permissions=all){
 const base:Ticket={ticketId:42,restaurantId:57,orderId:22,orderNumber:'ORD-KITCHEN-42',orderSource:'WAITER_POS',tableName:'QA-T04',status:'PENDING',orderStatus:'PLACED',priority:2,notes:'Serve together',createdAt:new Date(Date.now()-18*60000).toISOString(),items:[{ticketItemId:1,orderItemId:1,itemId:10,itemName:'Cheese Sandwich',quantity:2,variantName:'Large',status:'PENDING',notes:'No onions',addons:[{addonName:'Extra Cheese'}]}]}
 const done:Ticket={...base,ticketId:43,orderId:23,orderNumber:'ORD-KITCHEN-43',status:'READY',orderStatus:'SERVED',startedAt:new Date(Date.now()-50*60000).toISOString(),readyAt:new Date(Date.now()-40*60000).toISOString()}
 const pending:Ticket={...base,ticketId:44,orderId:24,orderNumber:'ORD-KITCHEN-44',tableName:'T-02',orderSource:'QR_CUSTOMER',priority:0,items:[{...base.items[0],quantity:1}]}
 const tickets=[base,done,pending],calls:Call[]=[]
 let role='CHEF',currentPermissions=permissions,send:((m:string)=>void)|undefined,failWrite=false,foreign=false
 await page.routeWebSocket('**/ws/kitchen?**',ws=>{send=m=>ws.send(m)})
 await page.route('**/api/v1/**',async route=>{
  const r=route.request(),url=new URL(r.url()),path=url.pathname.slice('/api/v1'.length)+url.search,method=r.method(),tenant=r.headers()['x-restaurant-id'],body=r.postDataJSON()
  calls.push({path,method,body,tenant})
  const reply=(json:object,status=200)=>route.fulfill({status,json})
  if(path==='/auth/login')return reply({accessToken:'chef-test-token',user:{name:'QA Chef'},memberships:[{restaurantId:57,restaurantName:'RestroCloud QA',status:'ACTIVE',role:'CHEF'}]})
  if(tenant!=='57'||r.headers().authorization!=='Bearer chef-test-token')return reply({error:{message:'Tenant denied'}},403)
  if(path==='/restaurants/current')return reply({restaurant:{restaurantId:57,restaurantName:'RestroCloud QA'},tenantContext:{restaurantId:57,role,permissions:currentPermissions}})
  if(path==='/kitchen/tickets'||path==='/kitchen/tickets?active=false')return reply({tickets:foreign?[{...base,restaurantId:99}]:path.endsWith('false')?tickets:tickets.filter(t=>!['SERVED','COMPLETED','CANCELLED'].includes(t.orderStatus))})
  const match=path.match(/^\/kitchen\/tickets\/(\d+)(?:\/(status|start|ready))?$/)
  if(match){const t=tickets.find(x=>String(x.ticketId)===match[1]);if(!t)return reply({error:{message:'Not found'}},404);if(method==='GET')return reply({ticket:t})
   if(failWrite){failWrite=false;return reply({error:{message:'Insufficient stock at preparation stage'}},409)}
   if(!currentPermissions.includes('kitchen.update'))return reply({error:{message:'Permission denied'}},403)
   if(match[2]==='status'&&method==='PATCH'){t.status=body.status;t.orderStatus=body.status}
   else if(match[2]==='start'&&method==='POST'){t.status='PREPARING';t.orderStatus='PREPARING';t.startedAt=new Date().toISOString()}
   else if(match[2]==='ready'&&method==='POST'){t.status='READY';t.orderStatus='READY';t.readyAt=new Date().toISOString()}
   else return reply({error:{message:'Unexpected transition'}},400)
   return reply({ticket:t})
  }
  return reply({error:{message:'Unexpected route '+path}},404)
 })
 await page.goto('/modern/#team');await page.getByLabel('Email').fill('chef@example.test');await page.getByLabel('Password').fill('fixture-password');await page.getByRole('button',{name:'Sign in',exact:true}).click()
 await expect(page.getByRole('heading',{name:'Kitchen board',exact:true})).toBeVisible()
 return {calls,base,pending,done,emit:(data:object)=>send?.(JSON.stringify(data)),fail:()=>failWrite=true,changeRole:()=>role='WAITER',revokeWrite:()=>currentPermissions=['kitchen.read'],foreign:()=>foreign=true}
}
const ticket=(page:Page,number='ORD-KITCHEN-42')=>page.locator('article').filter({hasText:number})
const confirm=(page:Page)=>page.getByRole('dialog').getByRole('button',{name:'Confirm',exact:true}).click()
const nav=(page:Page)=>page.getByRole('navigation',{name:'Kitchen navigation'})
const writes=(f:Awaited<ReturnType<typeof fixture>>)=>f.calls.filter(c=>c.method!=='GET'&&c.path!=='/auth/login')
test('chef gets dedicated board, actual ticket modifiers and no owner data',async({page})=>{
 const f=await fixture(page);await expect(ticket(page)).toBeVisible()
 await expect(ticket(page).getByText('Large',{exact:true})).toBeVisible();await expect(ticket(page).getByText('Note: No onions')).toBeVisible();await expect(ticket(page).getByText('+ Extra Cheese')).toBeVisible();await expect(ticket(page).getByText('Serve together')).toBeVisible()
 await expect(ticket(page,'ORD-KITCHEN-43')).toHaveCount(0);await expect(ticket(page).getByText('Over target')).toBeVisible()
 await expect(page.getByText('Owner workspace',{exact:true})).toHaveCount(0)
 expect(f.calls.every(c=>c.path.startsWith('/kitchen/')||c.path==='/restaurants/current'||c.path==='/auth/login')).toBe(true)
 if(process.env.KITCHEN_QA_SCREENSHOT)await page.screenshot({path:process.env.KITCHEN_QA_SCREENSHOT,fullPage:true})
 await page.getByLabel('Search kitchen tickets').fill('T-02');await expect(ticket(page)).toHaveCount(0);await expect(ticket(page,'ORD-KITCHEN-44')).toBeVisible()
 await page.getByLabel('Search kitchen tickets').fill('');await page.getByLabel('Order source').selectOption('WAITER_POS');await expect(ticket(page,'ORD-KITCHEN-44')).toHaveCount(0)
})
test('accept start and ready use exact tenant-scoped APIs and wait for confirmation',async({page})=>{
 const f=await fixture(page)
 await ticket(page).getByRole('button',{name:'Accept',exact:true}).click()
 expect(writes(f)).toHaveLength(0)
 await page.getByLabel('Reason (optional)').fill('Reviewed by chef');await confirm(page)
 await expect(page.getByRole('region',{name:'Accepted',exact:true}).locator('article').filter({hasText:'ORD-KITCHEN-42'})).toBeVisible()
 await ticket(page).getByRole('button',{name:'Start prep'}).click();await confirm(page)
 await expect(page.getByRole('region',{name:'Preparing',exact:true}).locator('article').filter({hasText:'ORD-KITCHEN-42'})).toBeVisible()
 await ticket(page).getByRole('button',{name:'Mark ready'}).click();await confirm(page)
 await expect(ticket(page).getByText('Awaiting waiter pickup')).toBeVisible()
 expect(writes(f).map(c=>[c.path,c.method,c.tenant,c.body])).toEqual([['/kitchen/tickets/42/status','PATCH','57',{status:'ACCEPTED',reason:'Reviewed by chef'}],['/kitchen/tickets/42/start','POST','57',{}],['/kitchen/tickets/42/ready','POST','57',{}]])
})
test('direct start is supported; stock conflict is visible and no auto retry occurs',async({page})=>{
 const f=await fixture(page);f.fail()
 await ticket(page).getByRole('button',{name:'Start prep'}).click();await expect(page.getByRole('dialog').getByText(/also accepts this pending order/)).toBeVisible();await confirm(page)
 await expect(page.getByRole('alert').filter({hasText:'Insufficient stock'})).toBeVisible()
 expect(writes(f)).toHaveLength(1);await expect(ticket(page).getByRole('button',{name:'Start prep'})).toBeVisible()
 await ticket(page).getByRole('button',{name:'Start prep'}).click();await confirm(page)
 await expect(ticket(page).getByRole('button',{name:'Mark ready'})).toBeVisible();expect(writes(f)).toHaveLength(2)
})
test('changed ticket invalidates confirmation before writing',async({page})=>{
 const f=await fixture(page);await ticket(page).getByRole('button',{name:'Accept',exact:true}).click()
 f.base.status='PREPARING';f.base.orderStatus='PREPARING'
 await confirm(page);await expect(page.getByRole('alert').filter({hasText:'Ticket changed since review'})).toBeVisible()
 expect(writes(f)).toHaveLength(0);await expect(ticket(page).getByRole('button',{name:'Mark ready'})).toBeVisible()
})
test('read-only chef has no update controls; no owner requests',async({page})=>{
 const f=await fixture(page,['kitchen.read']);await expect(page.getByText('Read-only kitchen access.',{exact:false})).toBeVisible()
 await expect(page.getByRole('button',{name:'Start prep'})).toHaveCount(0);await expect(page.getByRole('button',{name:'Accept',exact:true})).toHaveCount(0)
 await ticket(page).getByRole('button',{name:'View ticket'}).click();await expect(page.getByRole('dialog').getByText('Large',{exact:true})).toBeVisible()
 expect(writes(f)).toHaveLength(0)
})
test('role changed after confirmation opened blocks write and locks workspace',async({page})=>{
 const f=await fixture(page);await ticket(page).getByRole('button',{name:'Accept',exact:true}).click();f.changeRole();await confirm(page)
 await expect(page.getByRole('alert').filter({hasText:'Kitchen access unavailable'})).toBeVisible()
 expect(writes(f)).toHaveLength(0);await expect(ticket(page)).toHaveCount(0)
})
test('websocket event only reconciles same tenant; served order is removed from active board',async({page})=>{
 const f=await fixture(page);await expect(page.getByRole('status').filter({hasText:'Live connection'})).toBeVisible();await page.waitForTimeout(700)
 const before=f.calls.filter(c=>c.path==='/kitchen/tickets').length
 f.emit({type:'ORDER_SERVED',restaurantId:99,ticketId:42});await page.waitForTimeout(650);expect(f.calls.filter(c=>c.path==='/kitchen/tickets')).toHaveLength(before)
 f.base.status='READY';f.base.orderStatus='SERVED';f.emit({type:'ORDER_SERVED',restaurantId:57,ticketId:42})
 await expect(ticket(page)).toHaveCount(0);expect(f.calls.filter(c=>c.path==='/kitchen/tickets').length).toBeGreaterThan(before)
})
test('prep summary and history retain served ticket details and elapsed duration',async({page})=>{
 await fixture(page);await nav(page).getByRole('button',{name:'Prep summary'}).click()
 await expect(page.getByRole('img',{name:'Kitchen ticket distribution'})).toBeVisible()
 const row=page.getByRole('row').filter({hasText:'Cheese Sandwich'});await expect(row).toContainText('Large');await expect(row.getByRole('cell',{name:'3',exact:true})).toBeVisible()
 await nav(page).getByRole('button',{name:'Ticket history'}).click();await page.getByLabel('History status').selectOption('closed')
 const past=page.getByRole('row').filter({hasText:'ORD-KITCHEN-43'});await expect(past).toContainText('SERVED');await expect(past).toContainText('10m 00s');await past.getByRole('button',{name:'View ticket'}).click()
 await expect(page.getByRole('dialog').getByText('SERVED',{exact:true})).toBeVisible()
})
test('mobile no overflow, local layout/preferences and memory-only auth',async({page})=>{
 await page.setViewportSize({width:390,height:844});await fixture(page)
 await expect.poll(()=>page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth)).toBe(true)
 await page.getByRole('button',{name:'Kitchen preferences'}).click();await page.getByLabel('Order age target').selectOption('30');await page.getByRole('button',{name:'Close dialog'}).click();await expect(page.getByText('Over 30 min',{exact:true})).toBeVisible()
 await page.getByRole('button',{name:'Open kitchen navigation'}).click();await page.getByRole('dialog').getByRole('button',{name:'Prep summary'}).click()
 await expect(page.getByRole('heading',{name:'Prep summary',exact:true})).toBeVisible();await expect.poll(()=>page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth)).toBe(true)
 expect(await page.evaluate(()=>JSON.stringify({...localStorage,...sessionStorage}))).not.toContain('chef-test-token')
 await page.getByRole('button',{name:'Sign out',exact:true}).click();await expect(page.getByRole('button',{name:'Sign in',exact:true})).toBeVisible()
})
test('foreign tenant REST data fails closed; retry does not display foreign ticket',async({page})=>{
 const f=await fixture(page);await expect(ticket(page)).toBeVisible();f.foreign();await page.getByRole('button',{name:'Refresh kitchen'}).click()
 await expect(page.getByRole('alert').filter({hasText:'does not belong to this workspace'})).toBeVisible()
 await expect(ticket(page)).toHaveCount(0);expect(writes(f)).toHaveLength(0)
})
test('keyboard column reordering changes layout only and reset restores it',async({page})=>{
 const f=await fixture(page)
 const handle=page.getByRole('button',{name:'Reorder New orders column'})
 await handle.focus();await page.keyboard.press('ArrowRight')
 await expect.poll(()=>page.evaluate(()=>localStorage.getItem('restrocloud.kds.layout.57'))).toBe('["ACCEPTED","PENDING","PREPARING","READY"]')
 await page.getByRole('button',{name:'Reset columns'}).click()
 await expect.poll(()=>page.evaluate(()=>localStorage.getItem('restrocloud.kds.layout.57'))).toBe('["PENDING","ACCEPTED","PREPARING","READY"]')
 await page.waitForTimeout(350)
 const from=(await handle.boundingBox())!,to=(await page.getByRole('button',{name:'Reorder Accepted column'}).boundingBox())!
 await page.mouse.move(from.x+from.width/2,from.y+from.height/2);await page.mouse.down()
 await page.mouse.move(from.x+from.width/2+12,from.y+from.height/2,{steps:4})
 await page.mouse.move(to.x+to.width/2,to.y+to.height/2,{steps:14});await page.waitForTimeout(300);await page.mouse.up()
 await expect.poll(()=>page.evaluate(()=>localStorage.getItem('restrocloud.kds.layout.57'))).toBe('["ACCEPTED","PENDING","PREPARING","READY"]')
 await page.getByRole('button',{name:'Reset columns'}).click()
 expect(writes(f)).toHaveLength(0)
 await page.getByRole('button',{name:'Full screen kitchen'}).click();await expect(page.getByRole('button',{name:'Exit full screen'})).toBeVisible()
 await page.getByRole('button',{name:'Exit full screen'}).click();await expect(page.getByRole('button',{name:'Full screen kitchen'})).toBeVisible()
})
