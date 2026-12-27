import type {LucideIcon} from 'lucide-react'
import {Card} from './ui/card'
export function Metric({label,value,icon:Icon,note}:{label:string;value:string|number;icon:LucideIcon;note:string}){
 return <Card className="p-4 min-h-[113px]"><div className="flex justify-between items-start gap-2"><span className="text-sm text-muted-foreground font-medium">{label}</span><span className="rounded-lg bg-accent text-primary p-2 shrink-0"><Icon size={17}/></span></div><div className="mt-1 text-[clamp(1.3rem,2.4vw,1.8rem)] font-bold tracking-tight break-words">{value}</div><p className="mt-1 text-xs text-muted-foreground">{note}</p></Card>
}
