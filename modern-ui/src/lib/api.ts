export type Membership={restaurantId:string|number;restaurantName?:string;role?:string;status?:string}
export type Session={token:string;user:{name?:string;email?:string}|null;memberships:Membership[]}
export type Order={orderId:string|number;orderNumber:string;tableName?:string;status:string;paymentStatus:string;currency?:string;subtotal?:string;taxAmount?:string;totalAmount?:string;createdAt?:string;hasInvoice?:boolean}
export type Payment={paymentId:string|number;orderId:string|number;orderNumber:string;method:string;provider:string;currency?:string;amount:string;status:string;createdAt?:string;invoiceId?:string|number}
export type Item={itemId:string|number;name:string;categoryName?:string;description?:string;dietaryLabel?:string;price?:string;availabilityStatus?:string}
export type Category={categoryId:string|number;name:string;items?:Item[]}
export type Staff={memberId:string|number;name:string;email:string;role:string;status:string}
export type Table={tableId:string|number;tableName:string;capacity:number;status:string;hasQrCode?:boolean;openSessionCount?:number}
export type Refund={requestId:string|number;paymentId:string|number;reason:string;requestedBy:string|number;status:string;decisionNote?:string}
export type Usage={menuItemsUsed?:number;maxMenuItems?:number;employeesUsed?:number;maxEmployees?:number;tablesUsed?:number;maxTables?:number}
export type Restaurant={restaurantId:string|number;restaurantName?:string;currency?:string;plan?:{name?:string;code?:string}}
export type Invoice={invoiceId?:string|number;invoiceNumber:string;orderId:string|number;orderNumber:string;status:string;currency?:string;tableName?:string;issuedAt?:string;subtotal?:string;discountAmount?:string;taxAmount?:string;totalAmount?:string;items?:{quantity:number;itemName:string;unitPrice:string;lineTotal:string}[];receiptFooter?:string}
export class ApiError extends Error{constructor(message:string,public status:number){super(message)}}
async function json<T>(path:string,init:RequestInit):Promise<T>{
 const response=await fetch('/api/v1'+path,{...init,credentials:'same-origin',cache:'no-store'});
 const body=await response.json().catch(()=>({}));
 if(!response.ok)throw new ApiError(body?.error?.message||`Request failed (${response.status})`,response.status);
 return body as T
}
// Authentication only. Tokens remain in React memory, never stored in localStorage.
export async function login(email:string,password:string):Promise<Session>{
 const r=await json<{accessToken?:string;user?:Session['user'];memberships?:Membership[]}>('/auth/login',{method:'POST',headers:{'Content-Type':'application/json',Accept:'application/json'},body:JSON.stringify({email,password})});
 if(!r.accessToken)throw new Error('Sign-in returned no access token.');
 const memberships=(r.memberships??[]).filter(m=>m.status==='ACTIVE'&&['OWNER','MANAGER','CASHIER'].includes(m.role??''));
 if(!memberships.length)throw new Error('No active Owner, Manager or Cashier membership for this workspace.');
 return {token:r.accessToken,user:r.user??null,memberships}
}
export function get<T>(path:string,session:Session,restaurantId:string,signal?:AbortSignal){
 return json<T>(path,{method:'GET',signal,headers:{Accept:'application/json',Authorization:'Bearer '+session.token,'X-Restaurant-Id':restaurantId}})
}
