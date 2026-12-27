const assert=require('node:assert/strict');
const {readFileSync}=require('node:fs');
const vm=require('node:vm');
const source=readFileSync(require('node:path').join(__dirname,'../../frontend/shared/role-access.js'),'utf8');
const stores=new Map();
const storage={getItem:k=>stores.get(k)||null,setItem:(k,v)=>{stores.set(k,v);storage[k]=v},removeItem:k=>{stores.delete(k);delete storage[k]}};
let currentRole='WAITER',responseCode=200,redirect='',calls=[];
const makeResponse=(status,body)=>({ok:status===200,status,json:async()=>body});
const context={sessionStorage:storage,location:{origin:'http://localhost:8080',pathname:'/owner/',replace:p=>redirect=p},URL,
  fetch:async(path,opts)=>{calls.push([path,opts]);return makeResponse(responseCode,{tenantContext:{restaurantId:1,role:currentRole,permissions:[]}})}};
context.window=context;vm.createContext(context);vm.runInContext(source,context);
const gate=context.RoleAccess;
(async()=>{
 for(const [role,portal] of Object.entries({OWNER:'owner',MANAGER:'manager',WAITER:'waiter',CHEF:'kitchen',CASHIER:'cashier',INVENTORY_MANAGER:'inventory',SUPER_ADMIN:'admin'})){
   assert.equal(gate.home(role),'/'+portal+'/');
   assert(gate.canOpen(role,portal));
   assert.equal(gate.canOpen(role,'owner'),role==='OWNER');
   assert.equal(gate.canOpen(role,'admin'),role==='SUPER_ADMIN');
 }
 assert(!gate.canOpen('UNRECOGNIZED','owner'));
 const login={accessToken:'fixture',user:{name:'QA'},memberships:[{restaurantId:1,role:'OWNER',status:'ACTIVE'}]};
 const s=await gate.fromLogin(login);
 assert.equal(s.role,'WAITER');assert.equal(calls[0][1].headers['X-Restaurant-Id'],'1');
 gate.navigate(s);assert.equal(redirect,'/waiter/');assert(!gate.allowsLink('/owner/'));assert(gate.allowsLink('/waiter/'));
 // Direct owner URL: must redirect before even attempting to mount any UI.
 redirect='';await gate.boot('owner','/owner/app.js');assert.equal(redirect,'/waiter/');
 // Server rejection clears stale session and fails closed, regardless of cached role.
 responseCode=403;redirect='';await gate.boot('owner','/owner/app.js');assert.equal(redirect,'/?signin=1');assert.equal(gate.stored(),null);
 await assert.rejects(gate.fromLogin({...login,memberships:[{restaurantId:1,role:'WAITER',status:'INACTIVE'}]}));
 responseCode=200;currentRole='OWNER';assert.equal((await gate.fromLogin(login)).role,'OWNER');
 currentRole='UNRECOGNIZED';await assert.rejects(gate.fromLogin(login));
 responseCode=403;await assert.rejects(gate.fromLogin({accessToken:'fixture',memberships:[]}));
 assert.equal(calls.at(-1)[0],'/api/v1/admin/overview');
 console.log('PASS: seven role routes, owner/admin isolation, authoritative role override, direct URL denial, suspended membership, unknown role, admin probe and fail-closed session.');
})().catch(e=>{console.error(e);process.exitCode=1});
