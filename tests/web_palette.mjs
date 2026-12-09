import fs from 'node:fs/promises';
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';
import {spawn} from 'node:child_process';
import {setTimeout as delay} from 'node:timers/promises';

const [site, chromePath, evidence] = process.argv.slice(2);
if (!site || !chromePath || !evidence) throw Error('usage: node tests/web_palette.mjs <site> <Chrome> <evidence> [--embedded]');
await fs.mkdir(evidence,{recursive:true});
const profile = await fs.mkdtemp(path.join(os.tmpdir(),'inlay-web-palette-'));
const base = '/apps/palette/';
const embedded = process.argv[5] === '--embedded';
const mime = {'index.html':'text/html','loader.js':'text/javascript','inlay-web.js':'text/javascript','inlay-web.wasm':'application/wasm','app.inlaybundle':'application/octet-stream'};
const seen=[], errors=[];
let markWasmRequest;
const wasmRequested = new Promise(resolve => { markWasmRequest = resolve; });
const server=http.createServer(async(req,res)=>{
  const url = new URL(req.url,'http://localhost');
  if (embedded && url.pathname === '/embed.html')
    return res.writeHead(200,{'Content-Type':'text/html'}).end(
      '<style>body{margin:0}iframe{border:0;display:block;width:100vw;height:100vh}input{position:fixed;z-index:1}</style>' +
      '<input id="draft" aria-label="Host draft"><iframe title="Inlay app"></iframe>');
  const name=url.pathname===base?'index.html':url.pathname.slice(base.length);
  if(!url.pathname.startsWith(base)||!Object.hasOwn(mime,name)) return res.writeHead(404).end();
  if(name==='inlay-web.wasm') markWasmRequest(true);
  // Hold bundle headers until the runtime request starts. A serialized loader cannot proceed.
  if(name==='app.inlaybundle' && !await Promise.race([wasmRequested,delay(3000,false,{ref:false})]))
    return res.writeHead(504).end();
  try {const bytes=await fs.readFile(path.join(site,name));seen.push(name);res.writeHead(200,{'Content-Type':mime[name]}).end(bytes);}
  catch {res.writeHead(404).end();}
});
await new Promise(ok=>server.listen(0,'127.0.0.1',ok));
let child,ws,report={status:'FAIL',resources:seen,errors};
try {
  child=spawn(chromePath,['--headless=new','--no-first-run','--no-default-browser-check','--disable-background-networking','--disable-component-update','--remote-debugging-port=0','--user-data-dir='+profile,'about:blank'],{stdio:'ignore',windowsHide:true});
  let port,spawnError; child.on('error',e=>spawnError=e);
  for(let i=0;i<150&&!port;i++){if(spawnError)throw spawnError;try{port=(await fs.readFile(path.join(profile,'DevToolsActivePort'),'utf8')).split('\n')[0].trim();}catch{await delay(100);}}
  if(!port)throw Error('No private Chrome debugger');
  const tabs=await(await fetch('http://127.0.0.1:'+port+'/json/list')).json();
  ws=new WebSocket(tabs.find(t=>t.type==='page').webSocketDebuggerUrl);
  await new Promise((ok,no)=>{ws.onopen=ok;ws.onerror=no;});
  let id=0;const pending=new Map();
  ws.onmessage=e=>{const m=JSON.parse(e.data);if(pending.has(m.id)){pending.get(m.id)(m);pending.delete(m.id);}
    if(m.method==='Runtime.exceptionThrown')errors.push(m.params.exceptionDetails.exception?.description||m.params.exceptionDetails.text);
    if(m.method==='Runtime.consoleAPICalled'&&['warning','error'].includes(m.params.type))errors.push(m.params.args.map(a=>a.value||a.description).join(' '));};
  const rpc=(method,params={})=>new Promise((ok,no)=>{const n=++id;const timer=setTimeout(()=>no(Error(method+' timed out')),15000);pending.set(n,m=>{clearTimeout(timer);m.error?no(Error(m.error.message)):ok(m.result);});ws.send(JSON.stringify({id:n,method,params}));});
  const ev=async expression=>{const v=await rpc('Runtime.evaluate',{expression,returnByValue:true,awaitPromise:true});if(v.exceptionDetails)throw Error(v.exceptionDetails.exception?.description||v.exceptionDetails.text);return v.result.value;};
  await rpc('Page.enable');await rpc('Runtime.enable');
  report.browser=(await rpc('Browser.getVersion')).product;
  await rpc('Emulation.setDeviceMetricsOverride',{width:800,height:480,deviceScaleFactor:1,mobile:false});
  await rpc('Page.addScriptToEvaluateOnNewDocument',{source:`
    window.gpuProof={errors:[],submits:0};
    const request=GPUAdapter.prototype.requestDevice;
    GPUAdapter.prototype.requestDevice=async function(...a){const d=await request.apply(this,a);
      gpuProof.adapter={vendor:this.info.vendor,architecture:this.info.architecture,fallback:this.info.isFallbackAdapter};
      d.addEventListener('uncapturederror',e=>gpuProof.errors.push(e.error.message));return d;};
    const submit=GPUQueue.prototype.submit;
    GPUQueue.prototype.submit=function(...a){const r=submit.apply(this,a);gpuProof.submits++;return r;};
  `});
  const origin='http://127.0.0.1:'+server.address().port;
  await rpc('Page.navigate',{url:origin+(embedded?'/embed.html':base)});
  const scope=embedded?"document.querySelector('iframe')?.contentWindow":"window";
  if(embedded){
    for(let i=0;i<100&&!await ev("!!document.querySelector('#draft')");i++)await delay(20);
    for(const type of ['mousePressed','mouseReleased'])
      await rpc('Input.dispatchMouseEvent',{type,x:45,y:10,button:'left',buttons:type==='mousePressed'?1:0,clickCount:1});
    await rpc('Input.insertText',{text:'before'});
    if(!await ev("document.activeElement.id==='draft' && document.activeElement.value==='before'"))throw Error('Host draft did not receive input');
    await ev("document.querySelector('iframe').src="+JSON.stringify(base));
  }
  for(let n=0;n<450&&!await ev(scope+'.document.querySelector("#status")?.hidden');n++){if(errors.length)throw Error(errors.join('\n'));await delay(100);}
  if(!await ev(scope+'.document.querySelector("#status")?.hidden'))throw Error('No presented frame: '+await ev('document.body.innerText'));
  if(embedded){
    await rpc('Input.insertText',{text:' after'});
    report.hostDraft=await ev("document.querySelector('#draft').value");
    report.focusAfterBoot=await ev('document.activeElement.tagName');
    if(report.hostDraft!=='before after'||report.focusAfterBoot!=='INPUT')throw Error('App startup stole keyboard focus from the host draft: '+report.hostDraft);
    await ev("document.querySelector('#draft').hidden=true");
  }else{
    report.focusAfterBoot=await ev("document.activeElement?.id");
    if(report.focusAfterBoot!=='canvas')throw Error('Standalone app did not receive initial keyboard focus');
  }
  async function capture(label){
    const png=(await rpc('Page.captureScreenshot',{format:'png',fromSurface:true})).data;
    await fs.writeFile(path.join(evidence,label+'.png'),Buffer.from(png,'base64'));
    return ev('('+function(data){return (async()=>{const img=new Image();img.src='data:image/png;base64,'+data;await img.decode();
      const c=new OffscreenCanvas(img.width,img.height).getContext('2d');c.drawImage(img,0,0);
      const pixels=c.getImageData(0,0,img.width,img.height).data,colors=[0xE7A477,0x779477,0x628CAA,0xA27990];
      return colors.map(color=>{let n=0;for(let i=0;i<pixels.length;i+=4)if((pixels[i]<<16|pixels[i+1]<<8|pixels[i+2])===color)n++;return n;});})();}.toString()+')('+JSON.stringify(png)+')');
  }
  const click=async(x,y)=>{for(const type of ['mousePressed','mouseReleased'])await rpc('Input.dispatchMouseEvent',{type,x,y,button:'left',buttons:type==='mousePressed'?1:0,clickCount:1});};
  const waitState=async(label,expect)=>{for(let i=0;i<30;i++){const colors=await capture(label);if(expect(colors))return colors;await delay(80);}throw Error('Wrong swatch state: '+label);};
  report.initial=await waitState('initial',s=>s.every(n=>n>140));
  await click(85,78);
  for(const ch of 'moss'){const p={key:ch,code:'Key'+ch.toUpperCase(),windowsVirtualKeyCode:ch.toUpperCase().charCodeAt(0)};
    await rpc('Input.dispatchKeyEvent',{...p,type:'keyDown',text:ch});await rpc('Input.dispatchKeyEvent',{...p,type:'keyUp'});await delay(20);}
  report.filtered=await waitState('filtered',s=>s[1]>140&&s[0]===0&&s[2]===0&&s[3]===0);
  await click(311,78);
  report.cleared=await waitState('cleared',s=>s.every(n=>n>140));
  report.gpu=await ev(scope+'.gpuProof');
  if(!report.gpu.submits||report.gpu.errors.length||errors.length||seen.filter(x=>x==='inlay-web.wasm').length!==1||seen.filter(x=>x==='app.inlaybundle').length!==1)throw Error('Incomplete or invalid GPU/transfer proof');
  report.status='PASS';
}catch(e){report.error=String(e);process.exitCode=1;}
finally{
  if(ws?.readyState===1){ws.send(JSON.stringify({id:999999,method:'Browser.close'}));ws.close();}
  if(child&&child.exitCode===null){await Promise.race([new Promise(ok=>child.once('exit',ok)),delay(800)]);if(child.exitCode===null)child.kill();}
  server.closeAllConnections();server.close();
  if(path.dirname(profile)===os.tmpdir()&&path.basename(profile).startsWith('inlay-web-palette-'))
    await fs.rm(profile,{recursive:true,force:true,maxRetries:4,retryDelay:100}).catch(()=>{});
  console.log(JSON.stringify(report,null,2));await fs.writeFile(path.join(evidence,'result.json'),JSON.stringify(report,null,2)+'\n');
}
