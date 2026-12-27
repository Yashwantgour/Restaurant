// Run with Node + Playwright installed; serves only a local copy of frontend.
const {chromium}=require('playwright'), fs=require('fs'), assert=require('assert'), path=require('path'), http=require('http'), os=require('os');
const root=path.resolve(__dirname,'../../frontend');
const mime={'.html':'text/html; charset=utf-8','.js':'text/javascript; charset=utf-8','.css':'text/css; charset=utf-8','.ico':'image/x-icon'};
const server=http.createServer((req,res)=>{
 try {
  const name=decodeURIComponent(new URL(req.url,'http://localhost').pathname);
  if(name.startsWith('/api/')){res.writeHead(401,{'Content-Type':'application/json'});return res.end('{"message":"Test unauthenticated"}');}
  const dest=path.resolve(root,'.'+name+(name.endsWith('/')?'index.html':''));
  if(!dest.startsWith(root+path.sep)){res.writeHead(403);return res.end();}
  const data=fs.readFileSync(dest);res.writeHead(200,{'Content-Type':mime[path.extname(dest)]||'application/octet-stream'});res.end(data);
 }catch(_){res.writeHead(404);res.end();}
});
(async()=>{
await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
const origin='http://127.0.0.1:'+server.address().port;
const browser=await chromium.launch({headless:true,...(process.env.CHROMIUM_PATH?{executablePath:process.env.CHROMIUM_PATH}:{})});
const pages=['','owner/','kitchen/','waiter/','cashier/','inventory/','reports/','subscriptions/','customer/','admin/'];
const out=fs.mkdtempSync(path.join(os.tmpdir(),'restro-ui-screens-'));console.log('Screenshots:',out);
let problems=[];
for(const viewport of [{width:1440,height:900},{width:390,height:844}]){
 const context=await browser.newContext({viewport});
 await context.route('**/api/**',r=>r.fulfill({status:401,contentType:'application/json',body:'{"message":"Test unauthenticated"}'}));
 for(const path of pages){
  const page=await context.newPage(), errors=[];page.on('pageerror',e=>errors.push(e.message));
  await page.goto(origin+'/'+path);await page.waitForSelector('.rc-tools');
  const name=path.replace('/','')||'portal';
  await page.screenshot({path:`${out}/${name}-${viewport.width}-login.png`});
  let width=await page.evaluate(()=>document.documentElement.scrollWidth);
  if(width>viewport.width+2)problems.push(`${name} ${viewport.width} login scrollWidth ${width}`);
  await page.locator('.rc-tools button[aria-label="Switch to dark mode"]').click();
  assert.equal(await page.locator('html').getAttribute('data-rc-theme'),'dark');
  await page.reload();await page.waitForSelector('.rc-tools');
  assert.equal(await page.locator('html').getAttribute('data-rc-theme'),'dark');
  await page.locator('.rc-tools button[aria-label="Switch to light mode"]').click();
  if(name!=='customer'){
    await page.keyboard.press('Control+k'); await page.waitForSelector('.rc-palette[open]');
    await page.locator('.rc-palette-input').fill('reports');
    assert(await page.locator('.rc-palette-link').count()>0);
    await page.keyboard.press('Escape'); assert.equal(await page.locator('.rc-palette[open]').count(),0);
  }
  if(!['portal','customer'].includes(name)){
    // Layout-only fixture; no credentials and no server authorization bypass in production.
    await page.evaluate(()=>{
      document.querySelector('#loginPanel')?.classList.add('hidden');
      const workspace=document.querySelector('#workspace,#workspaceContent,#dashboard,#dashboardContent,#kdsWorkspace');
      workspace?.classList.remove('hidden');
      if(!workspace){
        const section=[...document.querySelectorAll('main > div.hidden')].find(x=>x.querySelector('.kpi-grid,.stats-grid,.plans-grid'));
        section?.classList.remove('hidden');
      }
      const body=document.querySelector('#recentOrdersBody');
      if(body)body.innerHTML='<tr><td>QA-001</td><td>Table 1</td><td>QR</td><td><span class="badge">PREPARING</span></td><td>UNPAID</td><td>INR 240.00</td><td>Sample</td><td>—</td></tr><tr><td>QA-002</td><td>Table 2</td><td>QR</td><td><span class="badge">READY</span></td><td>PAID</td><td>INR 350.00</td><td>Sample</td><td>—</td></tr>';
      const grid=document.querySelector('#tablesGrid');if(grid)grid.innerHTML='<div class="table-card"><strong>Sample table A</strong><span class="badge badge-available">AVAILABLE</span><select><option>AVAILABLE</option></select></div><div class="table-card"><strong>Sample table B</strong><span class="badge badge-occupied">OCCUPIED</span><select><option>OCCUPIED</option></select></div>';
    });
    await page.waitForTimeout(80);
    if(name==='owner')assert.equal(await page.locator('.rc-order-line').count(),2);
    if(name==='waiter'){await page.locator('.rc-table-controls select').selectOption('OCCUPIED');assert.equal(await page.locator('#tablesGrid .table-card:visible').count(),1);}
    if(viewport.width===390){const menu=page.locator('.rc-menu-toggle');await menu.click();assert.equal(await menu.getAttribute('aria-expanded'),'true');await menu.click();}
    else{await page.locator('.rc-focus-toggle').click();assert.equal(await page.locator('.sidebar').isVisible(),false);await page.locator('.rc-focus-toggle').click();}
    await page.screenshot({path:`${out}/${name}-${viewport.width}-workspace.png`});
    width=await page.evaluate(()=>document.documentElement.scrollWidth);if(width>viewport.width+2)problems.push(`${name} ${viewport.width} workspace scrollWidth ${width}`);
    await page.locator('.rc-tools button[aria-label="Switch to dark mode"]').click();await page.screenshot({path:`${out}/${name}-${viewport.width}-dark.png`});await page.locator('.rc-tools button[aria-label="Switch to light mode"]').click();
  }
  if(errors.length)problems.push(name+' '+errors.join('; '));
  console.log('checked',name,viewport.width);await page.close();
 }
 await context.close();
}
console.log(JSON.stringify(problems));await browser.close();server.close();if(problems.length)process.exitCode=1;
})().catch(e=>{console.error(e);server.close();process.exit(1)});
