import assert from 'node:assert/strict'
import {scaled,decimal,amount,stockBody,ingredientBody,overview,menus,recipes,lines,poBody,recipeSignature,openPO,supplierBody} from '../src/lib/inventory-model.ts'
const i={restaurantId:57,ingredientId:1,name:'Paneer',unit:'kg',category:'Dairy',currentQuantity:'5.000',lowStockThreshold:'2.000',isLowStock:false,isActive:true}
const s={restaurantId:57,supplierId:2,name:'QA Supplier',phone:null,email:null,address:null}
const v={deductionStage:'ACCEPTED',ingredients:[i],lowStockIngredients:[],suppliers:[s],purchaseOrders:[],recentTransactions:[]}
assert.equal(scaled('0.001')+scaled('0.002'),3n);assert.equal(decimal(-3n),'-0.003')
assert.throws(()=>amount('1.0001'));assert.throws(()=>scaled('1e3'));assert.throws(()=>amount('-1'))
assert.deepEqual(stockBody(i,'WASTAGE','-1.250','QA reason'),{ingredientId:1,transactionType:'WASTAGE',quantityDelta:'-1.250',notes:'QA reason'})
assert.throws(()=>stockBody(i,'WASTAGE','1','QA'));assert.throws(()=>stockBody(i,'PURCHASE','-1','QA'));assert.throws(()=>stockBody(i,'ADJUSTMENT','-6','QA'));assert.throws(()=>stockBody({...i,isActive:false},'PURCHASE','1','QA'))
assert.deepEqual(overview(v,'57'),v);assert.throws(()=>overview({...v,ingredients:[{...i,restaurantId:99}]},'57'))
assert.throws(()=>overview({...v,ingredients:[i,i]},'57'))
assert.throws(()=>menus({restaurantId:99,categories:[]},'57'));assert.throws(()=>recipes({menuItemId:2,ingredients:[]},1,[i]))
const l={ingredientId:'1',quantity:'1.250',unitCost:'20'}
assert.deepEqual(lines([l],[i],false),[{ingredientId:1,quantityRequired:'1.250'}]);assert.throws(()=>lines([l,l],[i],true));assert.throws(()=>lines([],[i],true))
assert.deepEqual(poBody('2','ORDERED',[l],v),{supplierId:2,status:'ORDERED',items:[{ingredientId:1,quantity:'1.250',unitCost:'20.00'}]})
assert.throws(()=>poBody('2','RECEIVED',[l],v));assert.equal(openPO({status:'RECEIVED'}),false)
assert.equal(ingredientBody({name:'Paneer',unit:'kg',category:'',lowStockThreshold:'2',currentQuantity:'3',isActive:'true'},false).currentQuantity,undefined)
assert.equal(supplierBody({name:'QA Supplier',email:'',phone:'',address:''}).email,null)
console.log('PASS: inventory tenant and ID checks, exact quantities, stock direction and non-negative balances, recipe uniqueness, PO states and input validation.')
import {readFileSync} from 'node:fs'
import {createRequire} from 'node:module'
const require=createRequire(import.meta.url)
const legacy=require('../../frontend/shared/role-access.js')
assert.equal(legacy.home('INVENTORY_MANAGER'),'/inventory/')
assert.equal(legacy.canOpen('INVENTORY_MANAGER','modern'),true)
assert.equal(legacy.canOpen('INVENTORY_MANAGER','owner'),false)
assert.equal(legacy.canOpen('INVENTORY_MANAGER','admin'),false)
assert.equal(readFileSync(new URL('../../frontend/shared/role-access.js',import.meta.url),'utf8'),readFileSync(new URL('../public/role-access.js',import.meta.url),'utf8'))
console.log('PASS: inventory legacy route preserved; React allowed, owner and admin denied; shared and public policy identical.')
