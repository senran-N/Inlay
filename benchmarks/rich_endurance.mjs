// node --expose-gc benchmarks/rich_endurance.mjs [characters] [cycles]
import assert from 'node:assert/strict';
import {createDocument,openDocument,compactDocument} from '../src/modules/rich.mjs';

const count=Number(process.argv[2]??100000),cycles=Number(process.argv[3]??1);
assert(Number.isSafeInteger(count)&&count>0&&count<=100000);
assert(Number.isSafeInteger(cycles)&&cycles>0);
if(!global.gc)throw new Error('Run Node with --expose-gc for the retained heap samples.');
const pattern=['a','中','😀','\n'];
const expected=pattern.join('').repeat(Math.floor(count/4))+pattern.slice(0,count%4).join('');
const heap=()=>{global.gc();return process.memoryUsage().heapUsed;};
function exercise(){
    const doc=createDocument('writer');
    const ms={};
    let updates=0;
    doc.subscribe(()=>{updates++});
    for(const action of ['append','undo','redo']){
        const start=performance.now();
        for(let j=0;j<count;j++){
            const op=action==='append'?doc.replace(j,j,pattern[j%4]):doc[action]();
            assert.equal(op.clock,updates);
            assert.equal(doc.length,action==='undo'?count-1-j:j+1);
            if(j%1000===0){
                assert.equal(doc.resolve(doc.cursor(doc.length)).head,doc.length);
                assert.equal(doc.indexAt(doc.byteAt(doc.length)),doc.length);
            }
        }
        ms[action]=performance.now()-start;
        assert.ok(doc.text===(action==='undo'?'':expected));
    }
    assert.equal(updates,count*3);
    const archive=doc.serialize(),packed=compactDocument(doc);
    assert.equal(doc.serialize(),archive);
    const peer=openDocument('peer',packed);
    assert.ok(peer.text===expected);assert.equal(peer.canUndo,false);
    const start=performance.now();
    const restored=openDocument('writer',archive);
    ms.open=performance.now()-start;
    assert.ok(restored.text===expected&&restored.serialize()===archive);
    assert.equal(restored.paragraph(count).index,Math.floor(count/4));
    assert.equal(restored.byteAt(count),Buffer.byteLength(expected));
    return {updates,ms,archiveBytes:Buffer.byteLength(archive),checkpointBytes:Buffer.byteLength(packed)};
}
const initialHeap=heap();
for(let cycle=1;cycle<=cycles;cycle++){
    const result=exercise();
    console.log(JSON.stringify({cycle,count,...result,initialHeap,retainedHeap:heap(),maxRssKiB:process.resourceUsage().maxRSS}));
}
