import type {Meta,StoryObj} from '@storybook/react'
import {ReportSummaryCard} from './ReportsConsole'
const meta={title:'RestroCloud/Reports/Report summary',component:ReportSummaryCard,args:{label:'Non-cancelled revenue',value:'₹12,450.00',note:'Order value, not collected cash'}} satisfies Meta<typeof ReportSummaryCard>
export default meta
type Story=StoryObj<typeof meta>
export const Revenue:Story={}
export const Empty:Story={args:{value:'₹0.00'}}
export const Large:Story={args:{value:'₹9,99,99,99,999.99'}}
export const Cancelled:Story={args:{label:'Cancelled amount',value:'₹1,250.00',note:'Order value, not refund amount'}}
