// Dependency-free UI-only mock DOM regression (not a real browser).
const fs=require('fs'),vm=require('vm'),assert=require('assert'),path=require('path');
const script=fs.readFileSync(path.join(__dirname,'../../frontend/shared/premium.js'),'utf8');
class Elem {
  constructor(tag='div'){this.tag=tag;this.children=[];this.attrs={};this.events={};this.classes=new Set();this.dataset={};this.style={};this.classList={contains:x=>this.classes.has(x),toggle:(x,v)=>{if(v===undefined)v=!this.classes.has(x);v?this.classes.add(x):this.classes.delete(x);return v;}};}
  setAttribute(k,v){this.attrs[k]=v;} getAttribute(k){return this.attrs[k];}
  removeAttribute(k){delete this.attrs[k];} append(...x){this.children.push(...x);} prepend(...x){this.children.unshift(...x);}
  addEventListener(k,fn){this.events[k]=fn;} click(){this.events.click?.();}
  get firstChild(){return this.children[0]}
  replaceChildren(...x){this.children=x;}
  getClientRects(){return [1]}
}
function base({small=false,page='owner',dark=false}={}){
 const header=new Elem(),sidebar=new Elem(),nav=new Elem(),shell=new Elem(),root=new Elem(),links=[new Elem('a'),new Elem('a')];
 const docNodes={}; links[0].attrs.href='#one';links[1].attrs.href='#two';nav.querySelectorAll=()=>links;sidebar.querySelector=()=>nav;sidebar.querySelectorAll=()=>links;sidebar.closest=()=>shell;
 const location={pathname:'/'+page+'/',hash:'#one'},events={},storage=dark?{'restrocloud.ui.theme.v1':'dark'}:{};
 const env={document:{documentElement:root,readyState:'complete',createElement:tag=>new Elem(tag),getElementById:id=>docNodes[id],querySelector:s=>s==='.sidebar'?sidebar:header},window:{addEventListener:(k,fn)=>events[k]=fn},matchMedia:()=>({matches:small,addEventListener:(k,fn)=>events.media=fn}),location,localStorage:{getItem:k=>storage[k],setItem:(k,v)=>storage[k]=v}, MutationObserver:class{constructor(fn){events.observe=fn;}observe(){}}};
 return {env,header,sidebar,nav,shell,root,links,location,events,storage,docNodes};
}
for(const small of [true,false]){
 const x=base({small});vm.runInNewContext(script,x.env);
 assert.equal(x.root.dataset.rcTheme,'light');
 const [home,focus,search,theme]=x.header.children[0].children,menu=x.sidebar.children[0];
 assert.equal(home.href,'/');assert.equal(search.hidden,true);theme.click();assert.equal(x.root.dataset.rcTheme,'dark');assert.equal(theme.attrs['aria-pressed'],'true');assert.equal(x.storage['restrocloud.ui.theme.v1'],'dark');
 theme.click();assert.equal(x.root.dataset.rcTheme,'light');
 assert.equal(x.sidebar.classList.contains('rc-collapsed'),small);menu.click();assert.equal(x.sidebar.classList.contains('rc-collapsed'),!small);
 focus.click();assert.equal(x.shell.classList.contains('rc-focus'),true);focus.click();assert.equal(x.shell.classList.contains('rc-focus'),false);
 x.location.hash='#two';x.events.hashchange();assert.equal(x.links[1].attrs['aria-current'],'location');assert.equal(x.links[0].attrs['aria-current'],undefined);
 x.links[1].click();if(small)assert.equal(x.sidebar.classList.contains('rc-collapsed'),true);
 x.events.media({matches:false});assert.equal(x.sidebar.classList.contains('rc-collapsed'),false);
}
{
 const x=base({dark:true,page:'owner'});
 const section=new Elem(),stats=new Elem(),table=new Elem();
 stats.after=node=>section.append(node);section.querySelector=()=>stats;
 function row(status){const cells=Array.from({length:8},()=>new Elem());cells[3].textContent=status;cells[3].querySelector=()=>new Elem();return {cells};}
 table.rows=[row('READY'),row('PREPARING'),row('READY'),{cells:[new Elem()]}];
 x.docNodes.overviewSection=section;x.docNodes.recentOrdersBody=table;
 vm.runInNewContext(script,x.env);assert.equal(x.root.dataset.rcTheme,'dark');
 const bars=section.children[0].children[1].children[2];
 assert.equal(bars.children.length,2);assert.equal(bars.children[0].children[0].children[1].textContent,'2');
 table.rows=[];x.events.observe();assert.equal(bars.children[0].textContent,'No orders to display yet.');
}
{
 const x=base({page:'waiter'});
 const grid=new Elem(),cards=['AVAILABLE','OCCUPIED'].map(status=>{const card=new Elem();card.querySelector=()=>({textContent:status});return card});
 grid.querySelectorAll=()=>cards;grid.before=node=>grid.controls=node;x.docNodes.tablesGrid=grid;
 vm.runInNewContext(script,x.env);
 const select=grid.controls.children[0].children[0];select.value='OCCUPIED';select.events.change();
 assert.equal(cards[0].classList.contains('rc-filtered'),true);assert.equal(cards[1].classList.contains('rc-filtered'),false);
 assert.equal(grid.controls.children[1].textContent,'1 of 2 tables');
 select.value='ALL';select.events.change();assert.equal(cards[0].classList.contains('rc-filtered'),false);
}
console.log('PASS: theme, persistence, desktop focus, mobile navigation, active sections, owner order counts and waiter filters');
