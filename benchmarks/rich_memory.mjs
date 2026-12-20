// Run in a fresh Node process per sample. Heap measurements force collection outside timers.
import assert from 'node:assert/strict';
import {pathToFileURL} from 'node:url';
const {createDocument,openDocument}=await import(process.argv[2]?pathToFileURL(process.argv[2]):'../src/modules/rich.mjs');
const count=Number(process.argv[3]??100000),mode=process.argv[4]??'type';
assert.ok(global.gc&&Number.isSafeInteger(count)&&count>0&&count%4===0);
assert.ok(['type','erase'].includes(mode));
const heap=()=>{global.gc();return process.memoryUsage().heapUsed;};
const start=heap();
const elapsed={};
function timed(name,work){const t=performance.now();const value=work();elapsed[name]=performance.now()-t;return value;}
const text=mode==='type'?'a中😀\n'.repeat(count/4):'a';
function build(){
    const doc=createDocument('w',mode==='type'?'':'a');
    const letters=['a','中','😀','\n'];
    timed('write',()=>{
        for(let i=0;i<count;i++){
            const op=mode==='type'?doc.replace(i,i,letters[i%4]):doc.replace(1,1+i%2,i%2?'':'x');
            assert.equal(op.kind,'replace');
            assert.equal(doc.length,mode==='type'?i+1:2-i%2);
        }
    });
    if(mode==='type')for(const action of ['undo','redo'])timed(action,()=>{
        for(let i=0;i<count;i++){
            assert.equal(doc[action]().kind,'toggle');
            assert.equal(doc.length,action==='undo'?count-1-i:i+1);
        }
    });
    assert.ok(doc.text===text);
    const live=heap()-start;
    const archive=timed('save',()=>doc.serialize());
    return {live,archive};
}
const {live,archive}=build();
const saved=heap();
const reopened=timed('open',()=>openDocument('w',archive));
assert.ok(reopened.text===text&&reopened.canUndo&&!reopened.canRedo);
assert.equal(reopened.byteAt(reopened.length),Buffer.byteLength(text));
const loaded=heap()-saved;
assert.ok(reopened.serialize()===archive);
const procs=process.resourceUsage();
assert.equal(reopened.undo().target,mode==='type'?count:count+1);
assert.ok(reopened.text===(mode==='type'?text.slice(0,-1):'ax'));
reopened.redo();assert.ok(reopened.text===text);
console.log(JSON.stringify({mode,count,live,loaded,bytes:Buffer.byteLength(archive),maxRssKiB:procs.maxRSS,ms:elapsed}));
