import assert from 'node:assert/strict'
import {validDate,validateRange,preset,monthToDate,reportPath,decimalValue,formatAmount,parseReport,csvCell,reportCsv} from '../src/lib/reports-model.ts'
const f={from:'2026-12-01',to:'2026-12-27',granularity:'weekly',limit:5},range={from:f.from,to:f.to},currency='INR'
assert.equal(validDate('2024-02-29'),true)
for(const d of ['2026-02-29','1999-01-01','2101-01-01','2026-04-31','2026-1-1'])assert.equal(validDate(d),false)
assert.throws(()=>validateRange({from:f.to,to:f.from}))
assert.throws(()=>validateRange({from:'2024-01-01',to:'2025-01-02'}))
assert.deepEqual(preset(7,new Date('2026-12-27T05:00Z')),{from:'2026-12-21',to:'2026-12-27'})
assert.deepEqual(monthToDate(new Date('2026-12-27T05:00Z')),{from:'2026-12-01',to:'2026-12-27'})
assert.equal(reportPath('products',f),'/reports/top-items?from=2026-12-01&to=2026-12-27&limit=5')
assert.equal(reportPath('inventory',f),'/reports/inventory?from=2026-12-01&to=2026-12-27')
assert.throws(()=>reportPath('sales',{...f,limit:51}))
assert.equal(decimalValue('99999999999999.99'),9999999999999999n)
assert.equal(formatAmount('1234567.90','INR'),'₹12,34,567.90')
assert.equal(formatAmount('-0.125',undefined,3),'−0.125')
for(const v of [12.3,'1e3','NaN','0.123',''])assert.throws(()=>decimalValue(v))
const p={range,currency,succeededCount:2,pendingCount:1,failedCount:0,refundedCount:1,succeededAmount:'99.00',refundedAmount:'15.00',netCollectedAmount:'99.00',breakdown:[{method:'UPI',status:'SUCCEEDED',transactionCount:2,totalAmount:'99.00'}]}
assert.equal(parseReport('payments',p,f).netCollectedAmount,'99.00')
assert.throws(()=>parseReport('payments',{...p,range:{...range,to:'2026-12-28'}},f))
assert.throws(()=>parseReport('payments',{...p,breakdown:[p.breakdown[0],p.breakdown[0]]},f))
const products={range,currency,items:[{itemId:1,itemName:'=HYPERLINK("evil")',categoryName:'Test',unitsSold:2,orderCount:1,revenue:'10.00'}]}
assert.equal(parseReport('products',products,f).items.length,1)
assert.match(reportCsv('products',products,f,'57'),/"'=HYPERLINK\(""evil""\)"/)
assert.match(reportCsv('payments',p,f,'57'),/"Server net collected","99.00"/)
for(const x of ['=1+1',' +cmd','@DDE','\t=evil','-cmd','\rhello'])assert.ok(csvCell(x).startsWith('"\''))
assert.equal(csvCell('-12.10'),'"-12.10"')
assert.equal(parseReport('categories',{range,currency,categories:[{categoryId:0,categoryName:'Uncategorized',itemCount:1,unitsSold:1,revenue:'2.00'}]},f).categories[0].categoryId,0)
const bucket={period:'2026-11-30',orderCount:1,paidOrderCount:1,subtotal:'1.00',taxAmount:'0.00',discountAmount:'0.00',grossRevenue:'1.00',paidRevenue:'1.00',averageOrderValue:'1.00'}
const s={range,currency,granularity:'weekly',totalOrders:1,paidOrders:1,totalSubtotal:'1.00',totalTax:'0.00',totalDiscount:'0.00',totalRevenue:'1.00',totalPaidRevenue:'1.00',averageOrderValue:'1.00',buckets:[bucket]}
assert.equal(parseReport('sales',s,f).buckets[0].period,'2026-11-30')
assert.throws(()=>parseReport('sales',{...s,buckets:[{...bucket,period:'2026-12-02'}]},f))
const i={range,activeIngredients:0,lowStockCount:0,items:[]}
const o={range,currency,activeOrders:0,completedOrders:1,cancelledOrders:0,totalOrders:1,nonCancelledRevenue:'1.00',averageOrderValue:'1.00',cancelledAmount:'0.00',recentCancelled:[]}
assert.equal(parseReport('inventory',i,f).items.length,0)
assert.throws(()=>parseReport('overview',{range,currency,orders:o,payments:{...p,currency:'USD'},inventory:i,sales:[bucket],topItems:[],categories:[]},f))
console.log('PASS: date boundaries, query filters, exact decimal formatting, response shapes and ranges, weekly buckets, currency consistency, server payment semantics, empty results and CSV formula protection.')
