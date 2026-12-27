import type {Meta,StoryObj} from '@storybook/react'
import {QuotaCard} from './SubscriptionConsole'
const meta={title:'RestroCloud/Subscription/Resource quota',component:QuotaCard,args:{label:'Employees',used:6,max:50}} satisfies Meta<typeof QuotaCard>
export default meta
type Story=StoryObj<typeof meta>
export const Available:Story={}
export const AtLimit:Story={args:{used:50}}
export const OverLimit:Story={args:{used:51}}
export const ZeroLimit:Story={args:{used:0,max:0}}
