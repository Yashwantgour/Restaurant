import type {Meta,StoryObj} from '@storybook/react'
import {Receipt} from './CashierConsole'
import type {BillingInvoice} from '../lib/cashier-model'
const invoice:BillingInvoice={restaurantId:57,orderId:21,invoiceId:5,orderNumber:'ORD-QA-21',invoiceNumber:'INV-QA-5',orderStatus:'COMPLETED',paymentStatus:'PAID',status:'PAID',currency:'INR',subtotal:'159.00',discountAmount:'10.00',taxAmount:'7.45',totalAmount:'156.45',issuedAt:'2026-12-27T10:00:00Z',tableName:'T-04',receiptFooter:'Thank you for dining with us.',items:[{itemName:'Cheese Sandwich',variantName:'Large',quantity:1,unitPrice:'159.00',lineTotal:'159.00'}]}
const meta={title:'RestroCloud/Cashier/Receipt',component:Receipt,args:{invoice,restaurantName:'RestroCloud QA'}} satisfies Meta<typeof Receipt>
export default meta
type Story=StoryObj<typeof meta>
export const Paid:Story={render:args=><div className="max-w-[420px] border bg-card p-5 rounded-xl"><Receipt {...args}/></div>}
export const Unpaid:Story={args:{invoice:{...invoice,status:'ISSUED',paymentStatus:'UNPAID',orderStatus:'SERVED'}}}
export const HistoricalUnknownCurrency:Story={args:{invoice:{...invoice,currency:null}}}
