import type {Meta,StoryObj} from '@storybook/react'
import {ClipboardList} from 'lucide-react'
import {Metric} from './Metric'
import {Status} from './Status'
import {Button} from './ui/button'
import {Dialog,DialogTrigger,DialogContent,DialogTitle,DialogDescription} from './ui/dialog'
const meta={title:'RestroCloud/Design system',component:Metric,args:{label:'Recent orders',value:9,icon:ClipboardList,note:'Illustrative fixture'}} satisfies Meta<typeof Metric>
export default meta
type Story=StoryObj<typeof meta>
export const MetricCard:Story={args:{label:'Recent orders',value:9,icon:ClipboardList,note:'Illustrative fixture'},render:args=><div className="w-72"><Metric {...args}/></div>}
export const Statuses:Story={render:()=> <div className="flex flex-wrap gap-2">{['COMPLETED','UNPAID','REFUNDED','CANCELLED','ACTIVE'].map(value=><Status key={value} value={value}/>)}</div>}
export const Buttons:Story={render:()=> <div className="flex gap-2"><Button>Primary</Button><Button variant="outline">Secondary</Button><Button disabled>Disabled</Button></div>}
export const AccessibleDialog:Story={render:()=> <Dialog><DialogTrigger asChild><Button>Open preview</Button></DialogTrigger><DialogContent><DialogTitle className="font-bold">Invoice preview</DialogTitle><DialogDescription className="mt-2 text-sm">Illustrative UI component. Escape closes this dialog.</DialogDescription></DialogContent></Dialog>}
