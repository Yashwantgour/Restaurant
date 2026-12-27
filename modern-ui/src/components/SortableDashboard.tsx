import {useState,type ReactNode} from 'react'
import {DndContext,closestCenter,PointerSensor,KeyboardSensor,useSensor,useSensors,type DragEndEvent} from '@dnd-kit/core'
import {SortableContext,useSortable,arrayMove,rectSortingStrategy,sortableKeyboardCoordinates} from '@dnd-kit/sortable'
import {CSS} from '@dnd-kit/utilities'
import {GripVertical,RotateCcw} from 'lucide-react'
import {Button} from './ui/button'
const defaults=['status','usage','activity','actions']
const key='restrocloud.react.dashboard-order.v1'
function readOrder(storageKey:string){
 try{const v:unknown=JSON.parse(localStorage.getItem(storageKey)||'null');if(Array.isArray(v)&&v.length===defaults.length&&new Set(v).size===defaults.length&&v.every(x=>defaults.includes(x)))return v as string[]}catch{}
 return defaults
}
function Tile({id,children}:{id:string;children:ReactNode}){
 const {attributes,listeners,setNodeRef,transform,transition,isDragging}=useSortable({id});
 return <div ref={setNodeRef} style={{transform:CSS.Transform.toString(transform),transition,zIndex:isDragging?5:undefined}} className="relative min-w-0">
  <button type="button" {...attributes} {...listeners} className="absolute top-3 right-3 z-10 p-1 text-muted-foreground rounded cursor-grab active:cursor-grabbing hover:bg-muted touch-none" aria-label={'Reorder '+id+' widget'}><GripVertical size={19}/></button>{children}
 </div>
}
export function SortableDashboard({widgets,storageKey=key}:{widgets:Record<string,ReactNode>;storageKey?:string}){
 const [ids,setIds]=useState(()=>readOrder(storageKey));
 const sensors=useSensors(useSensor(PointerSensor,{activationConstraint:{distance:6}}),useSensor(KeyboardSensor,{coordinateGetter:sortableKeyboardCoordinates}));
 function save(next:string[]){setIds(next);try{localStorage.setItem(storageKey,JSON.stringify(next))}catch{}}
 function move({active,over}:DragEndEvent){if(over&&active.id!==over.id){const a=ids.indexOf(String(active.id)),b=ids.indexOf(String(over.id));if(a>=0&&b>=0)save(arrayMove(ids,a,b))}}
 return <div><div className="flex items-center justify-between gap-2 mb-3"><span className="text-xs text-muted-foreground">Drag widget handles to arrange your dashboard.</span><Button size="sm" variant="ghost" onClick={()=>save(defaults)}><RotateCcw size={14}/> Reset layout</Button></div><DndContext sensors={sensors} collisionDetection={closestCenter} onDragEnd={move}><SortableContext items={ids} strategy={rectSortingStrategy}><div className="grid gap-4 xl:grid-cols-2">{ids.map(id=><Tile key={id} id={id}>{widgets[id]}</Tile>)}</div></SortableContext></DndContext></div>
}
