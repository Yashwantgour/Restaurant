import assert from 'node:assert/strict'
import {cents,decimal,money,ordersFrom,paymentsFrom,refundsFrom,verifyInvoice,verifyPayment,verifyRefund,discountBody,canBill,canCollect,paymentBody,refundEligible,refundReason,verificationBody,totalsByCurrency} from '../src/lib/cashier-model.ts'
const perms=['billing.read','billing.manage','billing.refund.request']
const o={restaurantId:57,orderId:21,orderNumber:'QA-21',status:'SERVED',paymentStatus:'UNPAID',hasInvoice:true,currency:'INR',subtotal:'100.00',discountAmount:'10.00',taxAmount:'4.50',totalAmount:'94.50',items:[{itemName:'Sandwich',quantity:1,unitPrice:'100.00',lineTotal:'100.00'}]}
const i={...o,invoiceId:5,invoiceNumber:'INV-5',status:'ISSUED',orderStatus:'SERVED',issuedAt:'2026-12-27T10:00:00Z'}
const p={restaurantId:57,paymentId:3,orderId:21,invoiceId:5,orderNumber:'QA-21',currency:'INR',amount:'94.50',method:'CASH',provider:'MANUAL',status:'SUCCEEDED',events:[]}
const r={requests:[],canRequest:true,canApprove:false,actorId:2}
assert.equal(cents('0.01')+cents('0.10'),11n);assert.equal(decimal(cents('94.50')),'94.50')
assert.throws(()=>cents('1.001'));assert.throws(()=>cents('NaN'));assert.throws(()=>cents('-1'))
assert.deepEqual(ordersFrom({orders:[o]},'57'),[o]);assert.throws(()=>ordersFrom({orders:[{...o,restaurantId:99}]},'57'));assert.throws(()=>paymentsFrom({payments:[p]},'57',999))
assert.throws(()=>verifyInvoice(i,'57',22));assert.throws(()=>verifyInvoice(i,'57',21,6));assert.throws(()=>verifyPayment(p,'99'))
assert.deepEqual(discountBody('amount','10','100.00'),{discountAmount:'10.00'});assert.deepEqual(discountBody('percent','12.5','100.00'),{discountPercent:'12.50'});assert.throws(()=>discountBody('amount','100.01','100.00'));assert.throws(()=>discountBody('percent','101','100.00'))
assert.equal(canBill(o,[],perms),true);assert.equal(canBill(o,[{...p,status:'PENDING'}],perms),false);assert.equal(canCollect(o,{...i,currency:null},[],perms),false);assert.equal(canCollect(o,{...i,totalAmount:'0.00'},[],perms),false)
assert.throws(()=>paymentBody(o,i,[],perms,'CASH',false));assert.deepEqual(paymentBody(o,i,[],perms,'CASH',true),{orderId:21,method:'CASH',amount:'94.50'});assert.deepEqual(paymentBody(o,i,[],perms,'ONLINE',false),{orderId:21,method:'ONLINE',amount:'94.50'})
assert.throws(()=>paymentBody(o,i,[],['billing.read'],'UPI',true))
assert.equal(refundEligible(p,r,perms),true);assert.equal(refundEligible({...p,method:'ONLINE'},r,perms),false);assert.equal(refundEligible(p,{...r,requests:[{paymentId:3,status:'PENDING'}]},perms),false);assert.equal(refundReason(' QA reason '),'QA reason');assert.throws(()=>refundReason('é'.repeat(121)))
assert.throws(()=>verifyRefund({requestId:1,paymentId:9,requestedBy:2,reason:'QA',status:'PENDING'},3))
const pending={...p,method:'ONLINE',provider:'RAZORPAY',status:'PENDING'}
const raw='  {"eventId":"fixture"}  ';assert.deepEqual(verificationBody(pending,perms,raw,'fixture-signature'),{paymentId:3,providerEvent:raw,signature:'fixture-signature'});assert.throws(()=>verificationBody(p,perms,raw,'sig'))
assert.deepEqual(totalsByCurrency([p,{...p,paymentId:4,currency:'USD',amount:'12.25'},{...p,paymentId:5,status:'REFUNDED'},{...p,paymentId:6,status:'PENDING'}],'SUCCEEDED'),[['INR',9450n],['USD',1225n]])
assert.match(money('94.50',null),/currency unknown/)
console.log('PASS: billing tenant and ID checks, exact decimal amounts, discount limits, pending protection, offline confirmation, refund eligibility, signed event passthrough and currency-separated totals.')
