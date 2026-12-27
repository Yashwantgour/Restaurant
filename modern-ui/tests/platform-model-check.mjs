import assert from 'node:assert/strict'
import {parseOverview,parseRestaurants,parseDetail,parseAudits,parsePlans,restaurantPath,auditPath,statusBody,draft,normalizeDraft,planFingerprint,restaurantFingerprint,verifyStatus,verifyPlan,planPatch,redactedMetadata,formatTotal} from '../src/lib/platform-model.ts'
const core={qr_ordering:true,kds:true,waiter:true,pos_cash:true,inventory:false,reports:false}
const p={planId:1,planCode:'FREE',planName:'Free',price:'0.00',billingCycle:'FREE',limits:{maxEmployees:5,maxTables:10,maxMenuItems:50},features:core,isActive:true}
const r={restaurantId:57,restaurantName:'QA',slug:'qa',restaurantType:'GENERAL',status:'ACTIVE',currency:'INR',ownerName:'Owner',ownerEmail:'owner@example.test',planCode:'FREE',planName:'Free',subscriptionStatus:'ACTIVE',employeeCount:4,tableCount:3,menuItemCount:8,orderCount:5,createdAt:'2026-12-27T00:00:00Z'}
const a={auditId:1,restaurantId:57,restaurantName:'QA',actorUserId:1,actorEmail:'admin@example.test',action:'RESTAURANT_SUSPENDED',entityType:'restaurants',entityId:'57',metadataJson:'{"password":"secret","reason":"QA"}',createdAt:r.createdAt}
const ov={totalRestaurants:1,activeRestaurants:1,suspendedRestaurants:0,totalUsers:4,activeUsers:3,totalOrders:5,nonCancelledOrderRevenue:'100.00',succeededPaymentsAmount:'80.00',subscriptionsByPlan:[{planCode:'FREE',planName:'Free',billingCycle:'FREE',activeCount:1,expiredCount:0,cancelledCount:0}]}
assert.equal(parseOverview(ov).totalRestaurants,1)
assert.throws(()=>parseOverview({...ov,totalRestaurants:0}))
assert.equal(parseRestaurants({restaurants:[r],count:1})[0].restaurantId,57)
assert.throws(()=>parseRestaurants({restaurants:[r,r],count:2}))
const detail={restaurant:{...r,address:null,phone:null,email:null,timezone:'UTC',taxRatePercent:'5.00',grossRevenue:'100.00',collectedPayments:'80.00',recentAuditLogs:[a]}}
assert.equal(parseDetail(detail,57).ownerName,'Owner')
assert.throws(()=>parseDetail(detail,58),/Unexpected restaurant ID/)
assert.throws(()=>parseDetail({restaurant:{...detail.restaurant,recentAuditLogs:[{...a,restaurantId:58}]}},57))
assert.throws(()=>parseAudits({auditLogs:[a],count:1},50,58))
assert.throws(()=>parseAudits({auditLogs:[a],count:1},50,57,'OTHER'))
assert.equal(parsePlans({plans:[p]}).length,1)
assert.equal(restaurantPath('SUSPENDED','QA & Test'),'/platform/restaurants?status=SUSPENDED&search=QA+%26+Test')
assert.throws(()=>restaurantPath('CLOSED',''))
assert.equal(auditPath('57','restaurant_suspended',100),'/platform/audit-logs?restaurantId=57&action=RESTAURANT_SUSPENDED&limit=100')
assert.throws(()=>auditPath('0','',50))
assert.throws(()=>auditPath('','',201))
assert.deepEqual(statusBody('SUSPENDED',' QA reason '),{status:'SUSPENDED',reason:'QA reason'})
assert.throws(()=>statusBody('SUSPENDED',' '))
const newDraft={...draft(),planCode:'QA_PRO',planName:'QA Pro',price:'29.1',features:{...core,inventory:true,reports:true}}
const n=normalizeDraft(newDraft);assert.equal(n.price,'29.10');assert.equal(n.maxEmployees,5)
assert.throws(()=>normalizeDraft({...newDraft,price:'1e3'}))
assert.throws(()=>normalizeDraft({...newDraft,maxEmployees:'0'}))
assert.throws(()=>normalizeDraft({...newDraft,maxTables:'4294967296'}))
assert.throws(()=>normalizeDraft({...newDraft,features:{...core,reports:true}}))
assert.throws(()=>normalizeDraft({...draft(p),isActive:false},p))
assert.throws(()=>normalizeDraft({...draft(p),planCode:'OTHER'},p))
assert.ok(!('planCode' in planPatch(normalizeDraft(draft(p),p),p)))
assert.notEqual(planFingerprint(p),planFingerprint({...p,price:'1.00'}))
assert.notEqual(restaurantFingerprint(r),restaurantFingerprint({...r,status:'SUSPENDED'}))
assert.equal(verifyStatus({restaurant:{...r,status:'SUSPENDED'}},57,'SUSPENDED').status,'SUSPENDED')
assert.throws(()=>verifyStatus({restaurant:r},57,'SUSPENDED'))
assert.equal(verifyPlan({plan:p},normalizeDraft(draft(p),p),1).planId,1)
assert.throws(()=>verifyPlan({plan:{...p,planId:2}},normalizeDraft(draft(p),p),1))
assert.match(redactedMetadata(a.metadataJson),/\[redacted\]/)
assert.ok(!redactedMetadata(a.metadataJson).includes('"secret"'))
assert.equal(formatTotal('1234567.90'),'12,34,567.90')
console.log('PASS: platform response scopes, server filters, exact decimals, quota validation, immutable plan code, fallback protection, feature dependency, review fingerprints, audit redaction, mutation response checks.')
import {readFileSync} from 'node:fs'
import vm from 'node:vm'
const shared=readFileSync(new URL('../../frontend/shared/role-access.js',import.meta.url),'utf8')
const modern=readFileSync(new URL('../public/role-access.js',import.meta.url),'utf8')
assert.equal(shared,modern)
let role='SUPER_ADMIN'
const c={URL,location:{origin:'http://localhost:8080'},sessionStorage:{getItem:()=>JSON.stringify({role})}}
c.window=c;vm.createContext(c);vm.runInContext(shared,c)
assert.equal(c.RoleAccess.canOpen('SUPER_ADMIN','modern'),false)
assert.equal(c.RoleAccess.allowsLink('/modern/?platform=admin'),true)
assert.equal(c.RoleAccess.allowsLink('/modern/'),false)
role='OWNER';assert.equal(c.RoleAccess.allowsLink('/modern/?platform=admin'),false)
assert.equal(c.RoleAccess.allowsLink('/modern/'),true)
console.log('PASS: legacy link opens dedicated platform mode only; existing tenant routing unchanged.')
