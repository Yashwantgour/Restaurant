import assert from 'node:assert/strict'
import fs from 'node:fs'
import vm from 'node:vm'
import {parseQr,parseMenu,parseSession,makeLine,totals,payload,freezeOrder,placed,parseOrder,validSlug,validToken,cents,currentCart} from '../src/lib/customer-model.ts'
const restaurant={slug:'qa-restaurant',restaurantName:'QA Restaurant',currency:'INR',taxRatePercent:'5.00'},table={tableName:'T-01',capacity:4,status:'AVAILABLE'},qr='a'.repeat(64),session='b'.repeat(64)
const dish={itemId:8,name:'Sandwich',description:'Test',price:'129.00',dietaryLabel:'VEG',availabilityStatus:'AVAILABLE',variants:[{variantId:9,name:'Large',priceDelta:'30.00'},{variantId:10,name:'Negative',priceDelta:'-150.00'}],addOns:[{addonId:11,name:'Cheese',price:'25.00'}]}
const menu={restaurant,categories:[{categoryId:3,name:'Snacks',items:[dish]}]}
assert.equal(parseQr({valid:true,restaurant,table},restaurant.slug).table.tableName,'T-01')
assert.throws(()=>parseQr({valid:true,restaurant,table},'different'))
assert.throws(()=>parseQr({valid:true,restaurant,table:{...table,status:'INACTIVE'}},''))
assert.equal(parseSession({sessionToken:session,session:{tableName:'T-01',status:'OPEN'}},table),session)
assert.throws(()=>parseSession({sessionToken:session,session:{tableName:'T-02',status:'OPEN'}},table))
assert.throws(()=>parseMenu(menu,'another'));assert.throws(()=>parseMenu({...menu,categories:[...menu.categories,...menu.categories]},restaurant.slug))
assert.equal(validSlug('foo-bar'),true);assert.equal(validSlug('../foo'),false);assert.equal(validToken(qr),true);assert.equal(validToken('x'.repeat(257)),false)
const line=makeLine(dish,'line',2,9,[11],'Less spicy')
assert.equal(line.unit,18400);assert.deepEqual(totals([line],'5.00'),{subtotal:36800,tax:1840,total:38640,count:2})
assert.equal(makeLine(dish,'line',1,10,[11],'').unit,2500)
assert.equal(totals([{...line,unit:1,quantity:1}],'50.00').tax,1)
for(const fn of [()=>makeLine(dish,'x',100,9,[],''),()=>makeLine(dish,'x',1,9,[11,11],''),()=>makeLine(dish,'x',1,6,[],''),()=>makeLine(dish,'x',1,9,[22],''),()=>makeLine({...dish,availabilityStatus:'UNAVAILABLE'},'x',1,9,[],''),()=>makeLine(dish,'x',1,9,[],'अ'.repeat(101)),()=>cents('1.001'),()=>cents('-1.00')])assert.throws(fn)
const contact={name:'QA Guest',phone:'1234567890',email:'qa@example.invalid',notes:'Water'}
assert.deepEqual(payload([line],contact,session),{items:[{itemId:8,quantity:2,variantId:9,addonIds:[11],notes:'Less spicy'}],sessionToken:session,notes:'Water',customer:{name:'QA Guest',phone:'1234567890',email:'qa@example.invalid'}})
assert.throws(()=>payload([line],{...contact,name:''},session))
assert.deepEqual(currentCart(parseMenu(menu,restaurant.slug),[line]),[line])
const p=freezeOrder({slug:restaurant.slug,table,sessionToken:'',qr},[line],contact)
assert.equal(p.recovery.length,64);assert.equal(p.qr,qr);assert.ok(!('sessionToken' in p.body))
const order={orderId:9,restaurantId:2,sessionId:3,tableName:'T-01',orderNumber:'ORD-9',orderSource:'QR_CUSTOMER',status:'PLACED',paymentStatus:'UNPAID',currency:'INR',subtotal:'368.00',taxAmount:'18.40',discountAmount:'0.00',totalAmount:'386.40',createdAt:'2026-12-28',items:[{itemName:'Sandwich',quantity:2,lineTotal:'368.00',addons:[]}],statusHistory:[]}
assert.equal(placed({order,sessionToken:session},p).sessionToken,session)
assert.throws(()=>placed({order:{...order,tableName:'T-02'},sessionToken:session},p))
assert.throws(()=>parseOrder({order:{...order,sessionId:4}},{tableName:table.tableName,expected:{restaurantId:2,sessionId:3}}))
assert.throws(()=>placed({order},p))
const script=fs.readFileSync(new URL('../../frontend/customer/app.js',import.meta.url),'utf8'),bridge=script.slice(0,script.indexOf('if (new URL(location.href).searchParams.get("legacy") === "1") {'))
function runBridge(href,pending){let target=null;vm.runInNewContext(bridge,{URL,URLSearchParams,location:{href,origin:'http://localhost:8080',replace:v=>target=v},window:{startCustomerLanding:cb=>{if(pending)cb(pending)}}});return target}
assert.equal(runBridge('http://localhost:8080/customer/',{slug:restaurant.slug,qr,expectsQr:true}),'/modern/?customer=1&slug=qa-restaurant#qr='+qr)
assert.equal(runBridge('http://localhost:8080/customer/?legacy=1',{}),null)
const head=fs.readFileSync(new URL('../index.html',import.meta.url),'utf8').match(/<script>([\s\S]*?)<\/script>/)[1]
let clean='';const window={};vm.runInNewContext(head,{URL,URLSearchParams,location:{href:'http://localhost:8080/modern/?customer=1&slug=qa-restaurant&sessionToken=secret#qr='+qr},window,history:{replaceState:(_,__,url)=>clean=url}})
assert.equal(clean,'/modern/?customer=1&slug=qa-restaurant');assert.equal(window.__customerLanding.qr,qr)
console.log('PASS: QR, menu/scope, session, exact cents, modifier validation, payload, idempotency recovery, order scope and early credential scrub.')
