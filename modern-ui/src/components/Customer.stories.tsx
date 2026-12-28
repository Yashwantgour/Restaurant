import type {Meta,StoryObj} from '@storybook/react'
import {CustomerDishCard} from './CustomerConsole'
const meta={title:'Customer/Menu dish',component:CustomerDishCard,args:{currency:'INR',disabled:false,onPick:()=>{},dish:{itemId:1,name:'Paneer Tikka',description:'Grilled paneer with spices',price:'180.00',dietaryLabel:'VEG',availabilityStatus:'AVAILABLE',variants:[],addOns:[]}}} satisfies Meta<typeof CustomerDishCard>
export default meta
type Story=StoryObj<typeof meta>
export const Available:Story={}
export const OutOfStock:Story={args:{dish:{...meta.args.dish,availabilityStatus:'OUT_OF_STOCK'}}}
