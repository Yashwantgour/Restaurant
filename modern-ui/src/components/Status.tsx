import {cn} from '@/lib/utils'
export function Status({value}:{value?:string}){
 const v=(value??'UNKNOWN').toUpperCase();
 const tone=['COMPLETED','SERVED','READY','PAID','SUCCEEDED','AVAILABLE','ACTIVE'].includes(v)?'good':['PENDING','PREPARING','PLACED','ACCEPTED','UNPAID','RESERVED','OCCUPIED'].includes(v)?'warn':['CANCELLED','REFUNDED','FAILED','REJECTED','INACTIVE','SUSPENDED','UNAVAILABLE'].includes(v)?'bad':'neutral'
 return <span className={cn('status',tone==='good'?'status-good':tone==='warn'?'status-warn':tone==='bad'?'status-bad':'status-neutral')}>{v.replaceAll('_',' ')}</span>
}
