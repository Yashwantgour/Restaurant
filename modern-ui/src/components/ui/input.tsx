import * as React from 'react'
import {cn} from '@/lib/utils'
export const Input=React.forwardRef<HTMLInputElement,React.InputHTMLAttributes<HTMLInputElement>>(({className,...props},ref)=><input ref={ref} className={cn('h-10 w-full min-w-0 rounded-lg border border-border bg-card px-3 text-sm outline-none placeholder:text-muted-foreground focus-visible:ring-2 focus-visible:ring-ring',className)} {...props}/>)
Input.displayName='Input'
