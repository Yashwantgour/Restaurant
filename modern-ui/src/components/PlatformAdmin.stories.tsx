import type {Meta,StoryObj} from '@storybook/react'
import {PlatformKpi} from './PlatformAdminConsole'
const meta={title:'RestroCloud/Platform/KPI',component:PlatformKpi,args:{label:'Registered restaurants',value:42,note:'Server count'}} satisfies Meta<typeof PlatformKpi>
export default meta
type Story=StoryObj<typeof meta>
export const Restaurants:Story={}
export const Empty:Story={args:{value:0}}
export const MixedCurrency:Story={args:{label:'Order value',value:'12,450.00',note:'Mixed currency raw server total'}}
