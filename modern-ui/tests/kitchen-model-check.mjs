import assert from 'node:assert/strict'
import {verifyTicket,verifyList,allowedTargets,transitionRequest,age,prepDuration,overdue,duration,productionTotals,eventRefresh,sortTickets,matches,isActive,safeId} from '../src/lib/kitchen-model.ts'
const perms=['kitchen.read','kitchen.update']
const t={restaurantId:57,ticketId:1,orderId:2,orderNumber:'ORD-QA',orderSource:'WAITER_POS',tableName:'QA-T04',status:'PENDING',orderStatus:'PLACED',priority:0,createdAt:'2026-12-27T10:00:00Z',items:[{ticketItemId:1,orderItemId:1,itemId:10,itemName:'Sandwich',quantity:2,status:'PENDING',variantName:'Large',notes:'No onions',addons:[{addonName:'Extra Cheese'}]}]}
assert.equal(verifyTicket(t,'57'),t);assert.throws(()=>verifyTicket(t,'99'));assert.throws(()=>verifyTicket(t,'57','2'));assert.throws(()=>verifyList({tickets:[t,t]},'57'));assert.throws(()=>verifyList({tickets:[{...t,restaurantId:99}]},'57'))
assert.throws(()=>safeId('1/ready'));assert.throws(()=>safeId(9007199254740992));assert.deepEqual(allowedTargets(t,perms),['ACCEPTED','PREPARING']);assert.deepEqual(allowedTargets(t,['kitchen.read']),[])
assert.deepEqual(transitionRequest(t,'ACCEPTED',perms,' QA '),{path:'/kitchen/tickets/1/status',method:'PATCH',body:{status:'ACCEPTED',reason:'QA'}})
assert.deepEqual(transitionRequest(t,'PREPARING',perms,''),{path:'/kitchen/tickets/1/start',method:'POST',body:{}})
const preparing={...t,status:'PREPARING',orderStatus:'PREPARING',startedAt:'2026-12-27T10:02:00Z'}
assert.deepEqual(transitionRequest(preparing,'READY',perms,''),{path:'/kitchen/tickets/1/ready',method:'POST',body:{}})
assert.throws(()=>transitionRequest(t,'READY',perms,''));assert.throws(()=>transitionRequest(t,'ACCEPTED',perms,'bad\nreason'));assert.throws(()=>transitionRequest(t,'ACCEPTED',perms,'é'.repeat(130)))
const ready={...preparing,status:'READY',orderStatus:'READY',readyAt:'2026-12-27T10:05:00Z'}
assert.deepEqual(allowedTargets(ready,perms),[]);assert.equal(isActive({...ready,orderStatus:'SERVED'}),false);assert.equal(isActive({...t,orderStatus:'CANCELLED'}),false)
const now=Date.parse('2026-12-27T10:16:00Z')
assert.equal(age(t,now),960);assert.equal(duration(age(t,now)),'16m 00s');assert.equal(prepDuration(ready,now),180);assert.equal(overdue(t,now,15),true);assert.equal(overdue(ready,now,15),false);assert.equal(age({...t,createdAt:'bad'},now),null)
assert.deepEqual(productionTotals([t,{...preparing,ticketId:4},ready]),[{item:'Sandwich',variant:'Large',quantity:4,tickets:2}])
assert.equal(matches(t,'cheese','WAITER_POS'),true);assert.equal(matches(t,'onions','QR_CUSTOMER'),false)
assert.equal(sortTickets([t,{...t,ticketId:3,priority:5}],'priority')[0].ticketId,3)
assert.equal(eventRefresh({restaurantId:57,type:'NEW_ORDER'},'57'),true);assert.equal(eventRefresh({restaurantId:99,type:'NEW_ORDER'},'57'),false);assert.equal(eventRefresh({type:'NEW_ORDER'},'57'),false);assert.equal(eventRefresh({restaurantId:57,type:'PONG'},'57'),false)
console.log('PASS: tenant isolation, ticket validation, kitchen transitions and reasons, timestamps, active lifecycle, production totals, sorting, search, and WebSocket event scope.')
