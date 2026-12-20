// Compare each workload in a fresh Node process: node --expose-gc benchmarks/rich_replay.mjs [module] [count] [workload]
import assert from 'node:assert/strict';
import {pathToFileURL} from 'node:url';
const {openDocument}=await import(process.argv[2]?pathToFileURL(process.argv[2]):'../src/modules/rich.mjs');
const n=Number(process.argv[3]||10000),mode=process.argv[4]||'mixed';
assert(global.gc&&n>0&&Number.isSafeInteger(n)&&n%4===0);
const hidden=mode==='hidden',visible=mode==='visible';
assert(hidden||visible||mode==='mixed');
function source(){
    const edits=['w',2];
    if(visible){
        edits.push(['seed:1:0','x']);
        for(let i=1;i<n;i++)edits.push('x');
    }else for(let i=0;i<n;i+=2)edits.push(['seed:1:0','x'],['seed:1:0']);
    if(!hidden)edits.push({actor:'w',clock:n+2,kind:'format',ranges:[[visible?'w:'+(n/2+1)+':0':'seed:1:0',1]],format:{bold:true}});
    return JSON.stringify({schema:6,blocks:[],groups:[['seed',1,['root','a']],edits]});
}
const archive=source();
const heap=()=>{global.gc();return process.memoryUsage().heapUsed;};
const start=heap(),before=performance.now(),doc=openDocument('w',archive),opened=performance.now();
const cursor={actor:'peer',anchor:'w:2:0',head:'w:'+n+':0'};
const result=doc.resolve(cursor),resolved=performance.now(),live=heap()-start;
assert.equal(result.anchor,visible?2:1);assert.equal(result.head,visible?n:1);
assert.equal(doc.text,visible?'a'+'x'.repeat(n):'a');
if(!hidden)assert.equal(doc.marksAt(visible?n/2:0).bold,true);
assert.equal(doc.serialize(),archive);
const peak=process.resourceUsage().maxRSS;
assert.ok(doc.undo());assert.equal(doc.text,hidden?'ax':visible?'a'+'x'.repeat(n):'a');
assert.ok(doc.redo());assert.equal(doc.length,visible?n+1:1);
console.log(JSON.stringify({n,mode,open:opened-before,resolve:resolved-opened,live,peak}));
