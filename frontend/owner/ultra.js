/* RestroCloud Ultra Owner 3.0: view, navigation, and read-only DOM presentation.
   No fetch, API requests, authentication or tenant business state. Existing
   app.js keeps full control over data, permissions, forms and mutations. */
(() => {
  "use strict";
  const ROUTES = {
    overviewSection: {view:"overviewSection", title:"Overview", desc:"Restaurant performance and operations."},
    ordersSection: {view:"ordersSection", title:"Orders", desc:"Review recent orders and manage eligible cancellations."},
    menuSection: {view:"menuSection", pane:"ultraMenuItems", title:"Menu builder", desc:"Manage dishes, categories, add-ons and variants."},
    menuCategories: {view:"menuSection", pane:"ultraMenuCategories", title:"Menu builder", desc:"Organize your catalog into categories."},
    menuModifiers: {view:"menuSection", pane:"ultraMenuModifiers", title:"Menu builder", desc:"Manage add-ons, variants and item attachments."},
    tablesSection: {view:"tablesSection", title:"Tables & QR", desc:"Manage dining tables, capacity and ordering QR codes."},
    employeesSection: {view:"employeesSection", title:"Team & roles", desc:"Manage employee invitations, roles and access."},
    profileSection: {view:"profileSection", title:"Settings", desc:"Manage business details and operational configuration."}
  };
  const normalize = x => String(x ?? "").trim().toLowerCase();
  const routeFor = hash => Object.hasOwn(ROUTES, String(hash).replace(/^#/, "")) ? String(hash).replace(/^#/, "") : "overviewSection";
  function pageSlice(records, query, status, page, size) {
    const q = normalize(query), s = normalize(status);
    const filtered = records.filter(r => (!q || normalize(r.search).includes(q)) && (!s || normalize(r.status) === s));
    const total = filtered.length;
    const limit = size === "all" ? Math.max(1,total) : Math.max(1,Number(size) || 10);
    const pageCount = Math.max(1,Math.ceil(total / limit));
    const current = Math.min(pageCount,Math.max(1,Number(page) || 1));
    const from = (current - 1) * limit;
    return {visible:filtered.slice(from,from+limit), total, page:current, pageCount, from:total?from+1:0, to:Math.min(total,from+limit)};
  }
  function orderSummary(records) {
    const counts = new Map();
    for (const o of records) { const s=String(o.status || "UNKNOWN").trim().toUpperCase(); counts.set(s,(counts.get(s)||0)+1); }
    return [...counts.entries()].sort((a,b) => b[1]-a[1] || a[0].localeCompare(b[0])).map(([status,count])=>({status,count}));
  }
  function parseQuota(value, hidden) {
    if (hidden) return null;
    const m=String(value).match(/:\s*(\d+)\s*\/\s*(\d+)(?:\s|$)/);
    if (!m) return null;
    const used=Number(m[1]), max=Number(m[2]);
    if (!Number.isSafeInteger(used)||!Number.isSafeInteger(max)) return null;
    return {used,max,percent:max>0?Math.min(100,used/max*100):0};
  }
  function utcDate(value) {
    // Only transform explicit ISO 8601 timestamps with a zone. Never guess a timezone.
    if (!/^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}(?:\.\d+)?(?:Z|[+-]\d{2}:\d{2})$/.test(String(value))) return String(value);
    const d=new Date(value); if (Number.isNaN(d.getTime())) return String(value);
    return new Intl.DateTimeFormat("en-GB",{dateStyle:"medium",timeStyle:"short",timeZone:"UTC"}).format(d)+" UTC";
  }
  if (typeof module!=="undefined" && module.exports) {module.exports={routeFor,pageSlice,orderSummary,parseQuota,utcDate};return;}
  const root=document.documentElement;
  root.dataset.rcPage="owner";
  const PREF="restrocloud.ui.theme.v1";
  const read=()=>{try{return localStorage.getItem(PREF);}catch(_){return null;}};
  const write=v=>{try{localStorage.setItem(PREF,v);}catch(_){}};
  root.dataset.rcTheme=read()==="dark"?"dark":"light";
  const $=id=>document.getElementById(id);
  const make=(tag,cls,text)=>{const e=document.createElement(tag);if(cls)e.className=cls;if(text!==undefined)e.textContent=text;return e;};
  const button=(text,cls="ultra-action")=>{const e=make("button",cls,text);e.type="button";return e;};
  const option=(value,label)=>{const e=make("option","",label);e.value=value;return e;};
  const listen=(node,fn,options={childList:true,subtree:true,characterData:true})=>{new MutationObserver(fn).observe(node,options);fn();};
  const COLORS={COMPLETED:"#36a676",READY:"#6bb7a3",SERVED:"#398ab7",PREPARING:"#d3a454",ACCEPTED:"#8b97d0",PLACED:"#6499c2",CANCELLED:"#de777e",PENDING:"#d3a454"};
  const FALLBACK=["#8199b3","#b69b7d","#9e91bf","#9da5a8"];
  function setup(){
    const workspace=$("workspace"),shell=document.querySelector(".app-shell"),sidebar=$("ultraSidebar");
    if (!workspace || !shell || !sidebar) return;
    const title=$("ultraPageTitle"), subtitle=$("ultraPageSubtitle"), mobile=$("ultraMobileMenu"), backdrop=$("ultraBackdrop"), collapse=$("ultraSidebarToggle");
    const media=matchMedia("(max-width: 900px)");
    const viewEls=[...workspace.children].filter(x=>x.classList.contains("ultra-view"));
    const paneEls=[...document.querySelectorAll(".ultra-menu-pane")];
    const navLinks=[...document.querySelectorAll(".ultra-nav .nav-item")];
    const subLinks=[...document.querySelectorAll(".ultra-menu-tabs a")];
    const visibleWorkspace=()=>!workspace.classList.contains("hidden");
    const loginVisible=()=>!$("loginPanel").classList.contains("hidden");
    let current=routeFor(location.hash), lastWorkspaceVisible=visibleWorkspace(), controllers=[], mobileOpen=false;
    function mobileDrawer(open,restore=false){
      mobileOpen=media.matches && open;
      shell.classList.toggle("ultra-drawer-open",mobileOpen);
      mobile.setAttribute("aria-expanded",String(mobileOpen));
      mobile.setAttribute("aria-label",mobileOpen?"Close navigation":"Open navigation");
      // A closed mobile drawer is removed from keyboard access by CSS visibility.
      if (restore) mobile.focus();
    }
    mobile.addEventListener("click",()=>mobileDrawer(!mobileOpen));
    backdrop.addEventListener("click",()=>mobileDrawer(false,true));
    collapse.addEventListener("click",()=>{
      const hidden=shell.classList.toggle("ultra-sidebar-hidden");
      collapse.textContent=hidden?"Show sidebar":"Hide sidebar";
      collapse.setAttribute("aria-expanded",String(!hidden));
    });
    media.addEventListener("change",()=>{
      mobileDrawer(false);shell.classList.remove("ultra-sidebar-hidden");
      collapse.textContent="Hide sidebar";collapse.setAttribute("aria-expanded","true");
    });
    document.addEventListener("keydown",e=>{if(e.key==="Escape"&&mobileOpen&&!document.querySelector("dialog[open]"))mobileDrawer(false,true);});
    const theme=$("ultraTheme");
    function themeLabel(){const dark=root.dataset.rcTheme==="dark";theme.textContent=dark?"☀ Light mode":"☾ Dark mode";theme.setAttribute("aria-pressed",String(dark));}
    themeLabel();theme.addEventListener("click",()=>{root.dataset.rcTheme=root.dataset.rcTheme==="dark"?"light":"dark";write(root.dataset.rcTheme);themeLabel();});
    function showRoute(focus=false){
      current=routeFor(location.hash);const r=ROUTES[current];
      for(const v of viewEls)v.hidden=v.id!==r.view;
      for(const p of paneEls)p.hidden=p.id!==(r.pane||"ultraMenuItems");
      for(const a of navLinks){const active=a.getAttribute("href")==="#"+r.view;a.classList.toggle("active",active);if(active)a.setAttribute("aria-current","page");else a.removeAttribute("aria-current");}
      for(const a of subLinks){const active=a.getAttribute("href")==="#"+current;a.classList.toggle("active",active);if(active)a.setAttribute("aria-current","page");else a.removeAttribute("aria-current");}
      title.textContent=visibleWorkspace()?r.title:loginVisible()?"Sign in":"Owner workspace";
      subtitle.textContent=visibleWorkspace()?r.desc:loginVisible()?"Sign in to manage your restaurant.":"Use Refresh data if the workspace is unavailable.";
      if(focus){mobileDrawer(false);title.focus({preventScroll:true});window.scrollTo(0,0);}
    }
    window.addEventListener("hashchange",()=>showRoute(true));
    document.addEventListener("click",e=>{
      const a=e.target.closest("a[href^='#']");
      if(!a)return;
      if(a.classList.contains("ultra-skip")){e.preventDefault();title.focus();return;}
      const hash=a.getAttribute("href"),key=hash.slice(1);
      if(!Object.hasOwn(ROUTES,key))return;
      // Prevent jumps to a hidden section; preserve hash history and browser Back.
      e.preventDefault();
      if(location.hash===hash)showRoute(true);else location.hash=hash;
    });
    const palette=$("ultraPalette"), search=$("ultraPaletteSearch"), result=$("ultraPaletteResults");
    const portalItems=[["/","Portal hub"],["/kitchen/","Kitchen display"],["/waiter/","Waiter console"],["/cashier/","Cashier & billing"],["/reports/","Reports"],["/inventory/","Inventory"],["/subscriptions/","Plans & usage"],["/customer/","Customer menu"],["/admin/","Platform admin"]];
    let previousFocus;
    function paletteRender(){
      const q=normalize(search.value), items=[];
      if(visibleWorkspace())for(const [id,r] of Object.entries(ROUTES))items.push(["#"+id,id==="menuCategories"?"Menu · categories":id==="menuModifiers"?"Menu · add-ons and variants":r.title,r.desc]);
      for(const [href,label] of portalItems.filter(([href])=>!window.RoleAccess||window.RoleAccess.allowsLink(href)))items.push([href,label,"Workspace portal"]);
      result.replaceChildren();
      for(const [href,label,desc] of items.filter(i=>normalize(i.join(" ")).includes(q))){
        const a=make("a","ultra-palette-link",label);a.href=href;a.append(make("small","",desc));a.addEventListener("click",()=>palette.close());result.append(a);
      }
      if(!result.children.length)result.append(make("p","ultra-empty","No matching pages."));
    }
    function openPalette(){
      if(typeof palette.showModal!=="function"||palette.open||document.querySelector("dialog[open]"))return;
      mobileDrawer(false);previousFocus=document.activeElement;search.value="";paletteRender();palette.showModal();search.focus();
    }
    $("ultraSearch").hidden=typeof palette.showModal!=="function";
    $("ultraSearch").addEventListener("click",openPalette);
    $("ultraPaletteClose").addEventListener("click",()=>palette.close());
    search.addEventListener("input",paletteRender);
    palette.addEventListener("close",()=>{if(previousFocus?.isConnected)previousFocus.focus();});
    palette.addEventListener("keydown",e=>{
      const options=[...result.querySelectorAll("a")],index=options.indexOf(document.activeElement);
      if(e.key==="ArrowDown"||e.key==="ArrowUp"){
        e.preventDefault();
        const n=index<0?(e.key==="ArrowDown"?0:options.length-1):index+(e.key==="ArrowDown"?1:-1);
        if(options[n])options[n].focus();else search.focus();
      }else if(e.key==="Enter"&&document.activeElement===search&&options.length){e.preventDefault();options[0].click();}
    });
    document.addEventListener("keydown",e=>{if((e.ctrlKey||e.metaKey)&&e.key.toLowerCase()==="k"){e.preventDefault();openPalette();}});
    function realRows(tbody){const cols=tbody.closest("table").tHead.rows[0].cells.length;return [...tbody.rows].filter(r=>r.cells.length===cols);}
    function cellText(cell){
      if(!cell)return "";
      const select=cell.querySelector("select");
      return select?String(select.value):cell.textContent.trim();
    }
    function tableController(id,{statusIndex=-1,label="records",statusLabel="Status"}={}){
      const body=$(id),wrap=body.closest(".table-wrap"),table=body.closest("table");
      table.setAttribute("aria-label",label+" list");
      wrap.tabIndex=0;wrap.setAttribute("aria-label",label+" table; scroll horizontally if needed");
      const tools=make("div","ultra-table-tools"), input=make("input","ultra-filter-input");input.type="search";input.placeholder="Search "+label.toLowerCase()+"…";input.setAttribute("aria-label","Search "+label);
      tools.append(input);
      let status=null;
      if(statusIndex>=0){status=make("select","ultra-filter-select");status.setAttribute("aria-label","Filter by "+statusLabel);status.append(option("","All "+statusLabel.toLowerCase()));tools.append(status);}
      const size=make("select","ultra-filter-select");size.setAttribute("aria-label","Rows per page");
      [10,25,50,"all"].forEach(v=>size.append(option(String(v),v==="all"?"All rows":v+" rows")));tools.append(size);
      wrap.before(tools);
      const empty=make("p","ultra-empty","No matching records.");empty.hidden=true;wrap.after(empty);
      const footer=make("div","ultra-table-footer"), count=make("span","muted");count.setAttribute("role","status");
      const prev=button("Previous"), next=button("Next"), actions=make("div","ultra-table-pages");actions.append(prev,next);footer.append(count,actions);empty.after(footer);
      let page=1;
      function update(){
        const rows=realRows(body);
        const records=rows.map(row=>({row,status:cellText(row.cells[statusIndex]),search:[...row.cells].slice(0,-1).map(cellText).join(" ")}));
        if(status){
          const old=status.value;
          const values=[...new Set(records.map(r=>r.status).filter(Boolean))].sort();
          // Preserve the user's selection when a refresh removes the last matching row.
          if(old&&!values.includes(old))values.push(old);
          status.replaceChildren(option("","All "+statusLabel.toLowerCase()),...values.map(x=>option(x,x.replaceAll("_"," "))));
          status.value=old;
        }
        const p=pageSlice(records,input.value,status?.value||"",page,size.value);page=p.page;
        const shown=new Set(p.visible.map(x=>x.row));for(const row of rows)row.classList.toggle("ultra-row-hidden",!shown.has(row));
        empty.hidden=!rows.length||p.total>0;
        count.textContent=p.total? "Showing "+p.from+"–"+p.to+" of "+p.total+(p.total!==rows.length?" matched ("+rows.length+" total)":""):"0 of "+rows.length+" records";
        prev.disabled=page<=1;next.disabled=page>=p.pageCount;
      }
      function reset(){input.value="";if(status)status.value="";page=1;size.value="10";update();}
      input.addEventListener("input",()=>{page=1;update();});
      status?.addEventListener("change",()=>{page=1;update();});
      size.addEventListener("change",()=>{page=1;update();});
      prev.addEventListener("click",()=>{page--;update();});next.addEventListener("click",()=>{page++;update();});
      body.addEventListener("change",update);
      listen(body,update);
      return {reset};
    }
    function orders(){
      return realRows($("recentOrdersBody")).map(row=>{
        const cells=row.cells;
        // Preserve the source timestamp and format the display only once.
        if(!cells[6].dataset.ultraRawDate){
          const raw=cells[6].textContent.trim();cells[6].dataset.ultraRawDate=raw;
          const formatted=utcDate(raw);if(formatted!==raw){cells[6].textContent=formatted;cells[6].title=raw;}
        }
        const status=cellText(cells[3]);const badge=cells[3].querySelector(".badge");if(badge)badge.dataset.ultraStatus=status;
        return {id:cellText(cells[0]),table:cellText(cells[1]),status,payment:cellText(cells[4]),total:cellText(cells[5]),date:cellText(cells[6])};
      });
    }
    function dashboard(){
      const records=orders(),chart=$("ultraOrderChart"),activity=$("ultraActivity");
      chart.replaceChildren();activity.replaceChildren();
      if(!records.length){chart.append(make("p","ultra-empty","No orders yet."));activity.append(make("p","ultra-empty","No recent orders."));return;}
      const summary=orderSummary(records), segments=[],legend=make("div","ultra-legend");let cursor=0;
      for(let i=0;i<summary.length;i++){
        const {status,count}=summary[i],color=COLORS[status]||FALLBACK[i%FALLBACK.length],end=cursor+count/records.length*100;
        segments.push(color+" "+cursor+"% "+end+"%");cursor=end;
        const item=make("div","ultra-legend-row"),dot=make("span","ultra-legend-dot");dot.style.backgroundColor=color;dot.setAttribute("aria-hidden","true");
        item.append(dot,make("span","",status.replaceAll("_"," ")),make("strong","",String(count)));legend.append(item);
      }
      const donut=make("div","ultra-donut");donut.style.backgroundImage="conic-gradient("+segments.join(",")+")";donut.setAttribute("role","img");donut.setAttribute("aria-label",records.length+" listed orders: "+summary.map(s=>s.status+" "+s.count).join(", "));
      const hole=make("div","ultra-donut-hole");hole.append(make("strong","",String(records.length)),make("small","","Listed orders"));donut.append(hole);chart.append(donut,legend);
      for(const o of records.slice(0,4)){
        const row=make("div","ultra-activity-row"),left=make("div","ultra-activity-detail"),right=make("div","ultra-activity-amount");
        left.append(make("strong","",o.id),make("small","",o.table+" · "+o.date));
        const badge=make("span","badge",o.status.replaceAll("_"," "));badge.dataset.ultraStatus=o.status;right.append(make("strong","",o.total),badge);row.append(left,right);activity.append(row);
      }
    }
    function quotas(){
      const parent=$("ultraUsage");parent.replaceChildren();
      for(const [id,label] of [["createItemFormQuota","Menu items"],["inviteEmployeeFormQuota","Employees"],["createTableFormQuota","Dining tables"]]){
        const source=$(id),q=parseQuota(source.querySelector("span").textContent,source.classList.contains("hidden"));
        const row=make("div","ultra-usage-row"),head=make("div","ultra-usage-head");head.append(make("strong","",label),make("span","muted",q?q.used+" / "+q.max:"Unavailable"));row.append(head);
        if(q){const track=make("div","ultra-meter");track.setAttribute("role","progressbar");track.setAttribute("aria-label",label+" usage");track.setAttribute("aria-valuemin","0");track.setAttribute("aria-valuemax",String(Math.max(q.max,q.used,1)));track.setAttribute("aria-valuenow",String(q.used));track.setAttribute("aria-valuetext",q.used+" of "+q.max);const fill=make("div","ultra-meter-fill");fill.style.width=q.percent+"%";if(source.classList.contains("at-limit")||(q.max>0&&q.used>=q.max))fill.classList.add("ultra-meter-limit");track.append(fill);row.append(track);}
        parent.append(row);
      }
    }
    // Register chart observer first so table search uses the formatted dates.
    listen($("recentOrdersBody"),dashboard,{childList:true,subtree:true,characterData:true});
    for(const id of ["createItemFormQuota","inviteEmployeeFormQuota","createTableFormQuota"])listen($(id),quotas,{attributes:true,attributeFilter:["class"],childList:true,subtree:true,characterData:true});
    controllers=[
      tableController("recentOrdersBody",{statusIndex:3,label:"Orders",statusLabel:"statuses"}),
      tableController("menuItemsBody",{statusIndex:5,label:"Menu items",statusLabel:"availability"}),
      tableController("categoriesBody",{label:"Categories"}),
      tableController("addonsBody",{label:"Add-ons"}),
      tableController("employeesBody",{statusIndex:3,label:"Employees",statusLabel:"statuses"}),
      tableController("tablesBody",{statusIndex:2,label:"Dining tables",statusLabel:"statuses"})
    ];
    listen(workspace,()=>{
      const now=visibleWorkspace();if(lastWorkspaceVisible&&!now)controllers.forEach(c=>c.reset());lastWorkspaceVisible=now;showRoute(false);
    },{attributes:true,attributeFilter:["class"]});
    listen($("loginPanel"),()=>showRoute(false),{attributes:true,attributeFilter:["class"]});
    root.classList.add("ultra-ready");showRoute(false);
  }
  if(document.readyState==="loading")document.addEventListener("DOMContentLoaded",setup,{once:true});else setup();
})();
