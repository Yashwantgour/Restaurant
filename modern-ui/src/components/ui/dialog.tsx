import * as DialogPrimitive from '@radix-ui/react-dialog'
import * as React from 'react'
import {X} from 'lucide-react'
import {cn} from '@/lib/utils'
// shadcn/ui-compatible source-owned Radix dialog, keyboard focus and Escape handled by Radix.
export const Dialog=DialogPrimitive.Root
export const DialogTrigger=DialogPrimitive.Trigger
export const DialogTitle=DialogPrimitive.Title
export const DialogDescription=DialogPrimitive.Description
export const DialogContent=React.forwardRef<React.ElementRef<typeof DialogPrimitive.Content>,React.ComponentPropsWithoutRef<typeof DialogPrimitive.Content>>(({className,children,...props},ref)=><DialogPrimitive.Portal><DialogPrimitive.Overlay className="fixed inset-0 z-40 bg-black/50"/><DialogPrimitive.Content ref={ref} className={cn('fixed z-50 left-1/2 top-1/2 max-h-[85dvh] w-[min(92vw,600px)] -translate-x-1/2 -translate-y-1/2 overflow-y-auto rounded-2xl border border-border bg-card p-6 shadow-2xl focus:outline-none',className)} {...props}>{children}<DialogPrimitive.Close className="absolute top-4 right-4 rounded-md p-1 hover:bg-accent focus-visible:ring-2 focus-visible:ring-ring" aria-label="Close dialog"><X size={20}/></DialogPrimitive.Close></DialogPrimitive.Content></DialogPrimitive.Portal>)
DialogContent.displayName='DialogContent'
