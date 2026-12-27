import {ApiError} from './api'
import {parseOverview} from './platform-model'
export type PlatformSession={token:string;name:string}
export async function adminRequest<T>(path:string,session?:PlatformSession,method='GET',body?:unknown,signal?:AbortSignal):Promise<T>{
 const r=await fetch('/api/v1'+path,{method,cache:'no-store',credentials:'same-origin',signal,headers:{Accept:'application/json',...(session?{Authorization:'Bearer '+session.token}:{}),...(body===undefined?{}:{'Content-Type':'application/json'})},...(body===undefined?{}:{body:JSON.stringify(body)})})
 const data=await r.json().catch(()=>null)
 if(!r.ok)throw new ApiError(data?.error?.message||'Platform request failed ('+r.status+').',r.status,data?.error?.code)
 if(!data||typeof data!=='object')throw Error('Invalid platform response.')
 return data as T
}
export async function adminLogin(email:string,password:string){
 const r=await adminRequest<{accessToken?:string;user?:{name?:string;email?:string}}>('/auth/login',undefined,'POST',{email,password})
 if(typeof r.accessToken!=='string'||!r.accessToken)throw Error('Sign-in returned no access token.')
 const session={token:r.accessToken,name:r.user?.name||r.user?.email||'Platform administrator'}
 // Never infer platform authority from login memberships or local session storage.
 const overview=parseOverview(await adminRequest('/admin/overview',session))
 return {session,overview}
}
