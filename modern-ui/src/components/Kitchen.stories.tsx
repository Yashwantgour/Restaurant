import type {Meta,StoryObj} from '@storybook/react'
import {KitchenTicketCard} from './KitchenConsole'
import {Button} from './ui/button'
import type {Ticket} from '../lib/kitchen-model'
const ticket:Ticket={ticketId:42,orderId:21,restaurantId:57,orderNumber:'ORD-KITCHEN-QA',orderSource:'WAITER_POS',tableName:'T-04',orderStatus:'PLACED',status:'PENDING',priority:1,createdAt:'2026-12-27T10:00:00Z',notes:'Serve together',items:[{ticketItemId:1,orderItemId:1,itemId:10,itemName:'Paneer Tikka',variantName:'Large',quantity:2,status:'PENDING',notes:'Less spicy',addons:[{addonName:'Extra chutney'}]}]}
const meta={title:'RestroCloud/Kitchen/Ticket card',component:KitchenTicketCard,args:{ticket,now:Date.parse('2026-12-27T10:05:00Z'),target:15}} satisfies Meta<typeof KitchenTicketCard>
export default meta
type Story=StoryObj<typeof meta>
export const Incoming:Story={render:args=><div className="max-w-[350px]"><KitchenTicketCard {...args}><Button className="w-full">Accept</Button></KitchenTicketCard></div>}
export const OverTarget:Story={args:{now:Date.parse('2026-12-27T10:20:00Z')}}
export const Ready:Story={args:{ticket:{...ticket,status:'READY',orderStatus:'READY',startedAt:'2026-12-27T10:02:00Z',readyAt:'2026-12-27T10:12:00Z'}}}
