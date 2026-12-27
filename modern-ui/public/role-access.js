/* Legacy portal routing. Server tenantContext is authoritative; storage is never a permission grant. */
(function(root){
  'use strict';
  const homes=Object.freeze({OWNER:'/owner/',MANAGER:'/manager/',WAITER:'/waiter/',CHEF:'/kitchen/',CASHIER:'/cashier/',INVENTORY_MANAGER:'/inventory/',SUPER_ADMIN:'/admin/'});
  const allowed=Object.freeze({OWNER:['owner','waiter','kitchen','cashier','inventory','reports','subscriptions','modern'],MANAGER:['manager','waiter','reports','modern'],WAITER:['waiter','modern'],CHEF:['kitchen','modern'],CASHIER:['cashier','modern'],INVENTORY_MANAGER:['inventory','modern'],SUPER_ADMIN:['admin']});
  const key='rc.role.session.v1';
  const page=()=>location.pathname.split('/').filter(Boolean)[0]||'';
  const home=role=>homes[role]||'/';
  const canOpen=(role,portal)=>Object.hasOwn(allowed,role)&&allowed[role].includes(portal);
  const active=members=>Array.isArray(members)?members.filter(m=>m.status==='ACTIVE'&&Object.hasOwn(homes,m.role)&&m.role!=='SUPER_ADMIN'): [];
  function stored(){try{return JSON.parse(sessionStorage.getItem(key)||'null')}catch{return null}}
  function clear(){
    for(const k of Object.keys(sessionStorage))if(k===key||/^(?:owner_|waiter_|kds_|cashier_|(?:inv|rpt|sub|adm)(?:AccessToken|User|Memberships)$)/.test(k))sessionStorage.removeItem(k);
  }
  function save(s){clear();sessionStorage.setItem(key,JSON.stringify(s))}
  async function request(path,token,id,options={}){
    const headers={Accept:'application/json',...(options.headers||{})};
    if(token)headers.Authorization='Bearer '+token;
    if(id)headers['X-Restaurant-Id']=String(id);
    const response=await fetch('/api/v1'+path,{...options,headers,cache:'no-store'});
    if(!response.ok)throw Object.assign(new Error('Workspace authorization failed ('+response.status+').'),{status:response.status});
    return response.json();
  }
  async function verify(s){
    if(!s?.token)throw new Error('Sign in required.');
    if(!s.restaurantId){
      await request('/admin/overview',s.token);
      return {...s,role:'SUPER_ADMIN',memberships:[]};
    }
    const result=await request('/restaurants/current',s.token,s.restaurantId);
    const c=result.tenantContext;
    if(!c||String(c.restaurantId)!==String(s.restaurantId)||!Object.hasOwn(homes,c.role)||c.role==='SUPER_ADMIN'||!Array.isArray(c.permissions))throw new Error('Invalid workspace authorization.');
    return {...s,role:c.role,permissions:c.permissions,memberships:active(s.memberships).map(m=>String(m.restaurantId)===String(s.restaurantId)?{...m,role:c.role}:m)};
  }
  async function fromLogin(data){
    if(!data.accessToken)throw new Error('No access token returned.');
    const memberships=active(data.memberships);
    if(!memberships.length&&data.memberships?.length)throw new Error('No active restaurant membership.');
    const first=memberships[0];
    return verify({token:data.accessToken,user:data.user||{},memberships,restaurantId:first?String(first.restaurantId):''});
  }
  function navigate(s){save(s);location.replace(home(s.role))}
  function allowsLink(href){
    const target=new URL(href,location.origin);
    if(target.origin!==location.origin)return true;
    const p=target.pathname.split('/').filter(Boolean)[0];
    if(p==='modern'&&target.searchParams.get('platform')==='admin')return stored()?.role==='SUPER_ADMIN';
    if(!p||p==='customer'||!Object.values(allowed).some(a=>a.includes(p)))return true;
    const s=stored();return !!s&&canOpen(s.role,p);
  }
  function prime(s,p){
    // Existing console adapters receive only the selected, verified tenant.
    const memberships=s.memberships.filter(m=>String(m.restaurantId)===String(s.restaurantId));
    const m=memberships[0]||{restaurantId:s.restaurantId,role:s.role};
    const user={...s.user,role:s.role,restaurantId:m.restaurantId,restaurantName:m.restaurantName};
    const put=(k,v)=>sessionStorage.setItem(k,typeof v==='string'?v:JSON.stringify(v));
    const prefix={owner:'owner',waiter:'waiter',kitchen:'kds',cashier:'cashier'}[p];
    if(prefix){
      put(prefix+'_access_token',s.token);put(prefix+'_restaurant_id',String(s.restaurantId));
      if(p==='owner'||p==='kitchen'){put(prefix+'_user',s.user);put(prefix+'_memberships',memberships)}
      else{put(prefix+'_restaurant_name',m.restaurantName||'');put(prefix+'_user_label',(s.user.name||'Staff')+' ('+s.role+')')}
    }else if(p!=='manager'){
      const q={inventory:'inv',reports:'rpt',subscriptions:'sub',admin:'adm'}[p];
      put(q+'AccessToken',s.token);put(q+'User',user);if(p!=='admin')put(q+'Memberships',memberships);
    }
  }
  async function boot(p,script){
    try{
      const s=await verify(stored());
      if(!canOpen(s.role,p)){navigate(s);return}
      save(s);prime(s,p);
      // Explicit tenant selector, never trust a cached role on a different tenant.
      const box=document.createElement('div');
      box.style.cssText='padding:8px 16px;background:#e9f1ed;color:#152e24;display:flex;gap:12px;align-items:center;flex-wrap:wrap';
      if(s.memberships.length>1){
        const label=document.createElement('label');label.textContent='Restaurant: ';
        const select=document.createElement('select');select.setAttribute('aria-label','Switch authorized restaurant');
        for(const m of s.memberships){const o=document.createElement('option');o.value=String(m.restaurantId);o.textContent=m.restaurantName||o.value;select.append(o)}
        select.value=String(s.restaurantId);label.append(select);box.append(label);
        select.addEventListener('change',async()=>{document.body.style.visibility='hidden';try{navigate(await verify({...s,restaurantId:select.value}))}catch{clear();location.replace('/?signin=1')}});
      }
      if(p==='manager'){
        const a=document.createElement('a');a.href='/modern/';a.textContent='Manager operations (sign in again)';box.append(a);
      }
      const logout=document.createElement('button');logout.type='button';logout.textContent='Sign out of workspace';logout.addEventListener('click',()=>{clear();location.replace('/?signin=1')});box.append(logout);
      document.body.prepend(box);
      document.addEventListener('click',e=>{const a=e.target.closest?.('a[href]');if(a&&!allowsLink(a.href)){e.preventDefault();return}if(e.target.closest?.('#logoutBtn')){e.preventDefault();e.stopImmediatePropagation();clear();location.replace('/?signin=1')}},true);
      const filter=()=>document.querySelectorAll('a[href]').forEach(a=>{if(!allowsLink(a.href)){a.hidden=true;a.style.setProperty('display','none','important')}});
      filter();new MutationObserver(filter).observe(document.body,{childList:true,subtree:true});
      if(script){const tag=document.createElement('script');tag.src=script;tag.onload=()=>{document.body.style.visibility='visible'};tag.onerror=()=>{clear();location.replace('/?signin=1')};document.body.append(tag)}
      else document.body.style.visibility='visible';
      let checking=false;
      async function recheck(){
        if(checking)return;checking=true;
        try{const updated=await verify(stored());if(!canOpen(updated.role,p)||updated.role!==s.role){navigate(updated)}}catch{clear();location.replace('/?signin=1')}finally{checking=false}
      }
      window.addEventListener('pageshow',e=>{if(e.persisted){document.body.style.visibility='hidden';location.reload()}});
      document.addEventListener('visibilitychange',()=>{if(!document.hidden)void recheck()});
      setInterval(recheck,30000);
    }catch{clear();location.replace('/?signin=1')}
  }
  const api={homes,home,canOpen,active,verify,fromLogin,navigate,clear,stored,allowsLink,boot};
  root.RoleAccess=api;
  if(typeof module!=='undefined')module.exports=api;
})(typeof window!=='undefined'?window:globalThis);
