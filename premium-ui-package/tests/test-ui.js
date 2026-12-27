// Node-only mock DOM regression for the presentation script.
const fs=require('fs'),vm=require('vm'),assert=require('assert');
const script=fs.readFileSync(require('path').join(__dirname,'../assets/premium.js'),'utf8');
class Elem {
  constructor(){this.children=[];this.attrs={};this.events={};this.classes=new Set();this.classList={contains:x=>this.classes.has(x),toggle:(x,v)=>{if(v===undefined)v=!this.classes.has(x);v?this.classes.add(x):this.classes.delete(x);return v;}};}
  setAttribute(k,v){this.attrs[k]=v;} getAttribute(k){return this.attrs[k];}
  removeAttribute(k){delete this.attrs[k];} append(x){this.children.push(x);} prepend(x){this.children.unshift(x);}
  addEventListener(k,fn){this.events[k]=fn;} click(){this.events.click?.();}
}
for(const small of [true,false]){
 const header=new Elem(),sidebar=new Elem(),nav=new Elem(),root={dataset:{}},links=[new Elem(),new Elem()];
 links[0].attrs.href='#one';links[1].attrs.href='#two';nav.querySelectorAll=()=>links;sidebar.querySelector=()=>nav;
 const location={hash:'#one'},events={},storage={};
 const env={document:{documentElement:root,readyState:'complete',createElement:()=>new Elem(),querySelector:s=>s==='.sidebar'?sidebar:header},window:{matchMedia:()=>({matches:small,addEventListener:(k,fn)=>events.media=fn}),addEventListener:(k,fn)=>events[k]=fn},location,localStorage:{getItem:k=>storage[k],setItem:(k,v)=>storage[k]=v}};
 vm.runInNewContext(script,env);
 assert.equal(root.dataset.rcTheme,'light');
 const tools=header.children[0],home=tools.children[0],theme=tools.children[1],menu=sidebar.children[0];
 assert.equal(home.href,'/');theme.click();assert.equal(root.dataset.rcTheme,'dark');assert.equal(theme.attrs['aria-pressed'],'true');assert.equal(storage['restrocloud.ui.theme.v1'],'dark');
 theme.click();assert.equal(root.dataset.rcTheme,'light');
 assert.equal(sidebar.classList.contains('rc-collapsed'),small);menu.click();assert.equal(sidebar.classList.contains('rc-collapsed'),!small);
 location.hash='#two';events.hashchange();assert.equal(links[1].attrs['aria-current'],'location');assert.equal(links[0].attrs['aria-current'],undefined);
 links[1].click();if(small)assert.equal(sidebar.classList.contains('rc-collapsed'),true);
 events.media({matches:false});assert.equal(sidebar.classList.contains('rc-collapsed'),false);
}
console.log('PASS: theme, persistence, link, mobile toggle, section state');
