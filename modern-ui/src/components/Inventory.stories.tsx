import type {Meta,StoryObj} from '@storybook/react'
import {StockHealth} from './InventoryConsole'
const meta={title:'RestroCloud/Inventory/Stock health',component:StockHealth,args:{item:{restaurantId:57,ingredientId:1,name:'Paneer',category:'Dairy',unit:'kg',currentQuantity:'12.500',lowStockThreshold:'3.000',isLowStock:false,isActive:true}}} satisfies Meta<typeof StockHealth>
export default meta
type Story=StoryObj<typeof meta>
export const Healthy:Story={}
export const LowStock:Story={args:{item:{...meta.args.item,currentQuantity:'1.200',isLowStock:true}}}
export const Inactive:Story={args:{item:{...meta.args.item,isActive:false}}}
