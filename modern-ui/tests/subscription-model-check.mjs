import assert from 'node:assert/strict'
import {parseOverview,parseSubscription,catalogPrice,mismatch,featureChanges,checkIntent,fingerprint,mutationRequest,verifyMutation} from '../src/lib/subscription-model.ts'
const core={qr_ordering:true,kds:true,waiter:true,pos_cash:true,inventory:false,reports:false}
const free={planId:1,planCode:'FREE',planName:'Free',price:'0.00',billingCycle:'FREE',limits:{maxEmployees:5,maxTables:10,maxMenuItems:50},features:core,isActive:true}
const pro={...free,planId:2,planCode:'PRO',planName:'Pro',price:'999.00',billingCycle:'MONTHLY',limits:{maxEmployees:50,maxTables:100,maxMenuItems:1000},features:{...core,inventory:true,reports:true}}
const usage={...pro.limits,employeesUsed:6,tablesUsed:4,menuItemsUsed:9,employeesAtLimit:false,tablesAtLimit:false,menuItemsAtLimit:false}
const s={restaurantId:57,subscriptionId:4,planId:2,planCode:'PRO',planName:'Pro',price:'999.00',billingCycle:'MONTHLY',status:'ACTIVE',isExpired:false,effectivePlanCode:'PRO',startDate:'2026-12-01T00:00:00Z',endDate:'2026-12-31T00:00:00Z',daysRemaining:4,features:pro.features,usage}
const d={subscription:s,availablePlans:[free,pro],history:[]}
assert.equal(parseOverview(d,'57').subscription.planCode,'PRO')
assert.throws(()=>parseOverview(d,'58'),/different restaurant/)
assert.throws(()=>parseOverview({...d,availablePlans:[pro,pro]},'57'),/Duplicate/)
assert.throws(()=>parseOverview({...d,availablePlans:[{...pro,features:{...core,reports:true}}]},'57'),/requires Inventory/)
assert.throws(()=>parseSubscription({...s,usage:{...usage,employeesAtLimit:true}},'57'),/flags/)
assert.equal(catalogPrice('1234567.10'),'12,34,567.10')
assert.throws(()=>catalogPrice('1e3'))
assert.deepEqual(mismatch(usage,free.limits).map(a=>a.label),['Employees'])
assert.throws(()=>checkIntent(d,{kind:'cancel',code:'FREE'}),/exceeds/)
assert.throws(()=>checkIntent(d,{kind:'switch',code:'PRO'}),/already/)
const renew={kind:'renew',code:'PRO'}
assert.equal(checkIntent(d,renew).planCode,'PRO')
assert.equal(fingerprint(d,renew),fingerprint({...d,subscription:{...s,daysRemaining:3}},renew))
assert.notEqual(fingerprint(d,renew),fingerprint({...d,availablePlans:[free,{...pro,price:'1000.00'}]},renew))
assert.deepEqual(mutationRequest(renew),{path:'/subscriptions/renew',body:{planCode:'PRO'}})
assert.deepEqual(mutationRequest({kind:'switch',code:'FREE'}),{path:'/subscriptions/upgrade',body:{planCode:'FREE'}})
assert.deepEqual(mutationRequest({kind:'cancel',code:'FREE'}),{path:'/subscriptions/cancel',body:undefined})
assert.throws(()=>verifyMutation({subscription:s},'57',renew,s),/extend/)
assert.equal(verifyMutation({subscription:{...s,endDate:'2027-01-30T00:00:00Z'}},'57',renew,s).subscriptionId,4)
assert.equal(featureChanges(pro.features,free.features).filter(x=>!x.enabled).length,2)
const expired={...s,status:'EXPIRED',isExpired:true,effectivePlanCode:'FREE',features:core,usage:{...usage,...free.limits,employeesAtLimit:true},daysRemaining:-1}
assert.equal(parseSubscription(expired,'57').effectivePlanCode,'FREE')
assert.equal(checkIntent({...d,subscription:expired},renew).planCode,'PRO')
const zero={...s,subscriptionId:0,planId:0,planCode:'FREE',planName:'Free',price:'0.00',billingCycle:'FREE',effectivePlanCode:'FREE',startDate:'',endDate:null,daysRemaining:null,features:core,usage:{...usage,...free.limits,employeesAtLimit:true}}
assert.equal(parseSubscription(zero,'57').subscriptionId,0)
assert.throws(()=>checkIntent({...d,subscription:zero},{kind:'renew',code:'FREE'}))
console.log('PASS: tenant scope, exact catalog prices, entitlements, quotas, fallback/expiry, action validation, review fingerprints and renewal response verification.')
