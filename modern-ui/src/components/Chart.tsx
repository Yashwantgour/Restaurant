import {useEffect,useRef} from 'react'
import * as echarts from 'echarts/core'
import {PieChart,BarChart} from 'echarts/charts'
import {TooltipComponent,LegendComponent,GridComponent} from 'echarts/components'
import {CanvasRenderer} from 'echarts/renderers'
import type {EChartsCoreOption} from 'echarts/core'
echarts.use([PieChart,BarChart,TooltipComponent,LegendComponent,GridComponent,CanvasRenderer])
export function Chart({option,label,dark}:{option:EChartsCoreOption;label:string;dark:boolean}){
 const ref=useRef<HTMLDivElement>(null)
 useEffect(()=>{
  if(!ref.current)return;
  const chart=echarts.init(ref.current,dark?'dark':undefined,{renderer:'canvas'});
  chart.setOption({...option,backgroundColor:'transparent',animation:!window.matchMedia('(prefers-reduced-motion: reduce)').matches});
  const observer=new ResizeObserver(()=>chart.resize());observer.observe(ref.current);
  return()=>{observer.disconnect();chart.dispose()}
 },[option,dark])
 return <div ref={ref} className="w-full h-[250px]" role="img" aria-label={label}/>
}
