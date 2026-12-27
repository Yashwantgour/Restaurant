import {clsx,type ClassValue} from 'clsx'
import {twMerge} from 'tailwind-merge'
export function cn(...inputs:ClassValue[]){return twMerge(clsx(inputs))}
export function money(value: string | number | undefined, currency?:string){
 if(value===undefined||value===null||value==='')return '—';
 const n=Number(value);if(!Number.isFinite(n))return '—';
 if(currency&&/^[A-Z]{3}$/.test(currency)){try{return new Intl.NumberFormat('en-IN',{style:'currency',currency,maximumFractionDigits:2}).format(n)}catch{}}
 return currency?currency+' '+String(value):String(value)
}
export function dateLabel(value?:string){
 if(!value)return '—';
 if(!/^\d{4}-\d{2}-\d{2}T.*(?:Z|[+-]\d{2}:\d{2})$/.test(value))return value;
 const d=new Date(value);return Number.isNaN(d.getTime())?value:new Intl.DateTimeFormat('en-GB',{dateStyle:'medium',timeStyle:'short',timeZone:'UTC'}).format(d)+' UTC'
}
