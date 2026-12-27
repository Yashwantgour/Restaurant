import type {Meta,StoryObj} from '@storybook/react'
import {WaiterTableTile} from './WaiterConsole'
import {Button} from './ui/button'
const meta={title:'RestroCloud/Waiter/Table cards',component:WaiterTableTile,args:{table:{tableId:1,tableName:'T-01',capacity:4,status:'AVAILABLE',activeOrderCount:0,readyOrderCount:0,openSessionCount:0}}} satisfies Meta<typeof WaiterTableTile>
export default meta
type Story=StoryObj<typeof meta>
export const Available:Story={render:args=><div className="max-w-[320px]"><WaiterTableTile {...args}><Button className="w-full">New order</Button></WaiterTableTile></div>}
export const Occupied:Story={args:{table:{tableId:2,tableName:'T-02',capacity:6,status:'OCCUPIED',activeOrderCount:3,readyOrderCount:1,openSessionCount:1}},render:args=><div className="max-w-[320px]"><WaiterTableTile {...args}/></div>}
export const Reserved:Story={args:{table:{tableId:3,tableName:'T-03',capacity:2,status:'RESERVED',activeOrderCount:0,readyOrderCount:0,openSessionCount:0}}}
