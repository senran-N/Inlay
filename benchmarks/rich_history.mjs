// Run with node --expose-gc. Setup, archive checks and forced GC are outside the edit timer.
import assert from 'node:assert/strict';
import {pathToFileURL} from 'node:url';
const {createDocument,openDocument,compactDocument}=await import(process.argv[2]?pathToFileURL(process.argv[2]):'../src/modules/rich.mjs');
const sizes=(process.argv[3]||'0,1000,10000').split(',').map(Number);
const steps=Number(process.argv[4]||40);
assert(Number.isSafeInteger(steps)&&steps>0&&steps%4===0);
const initial='a😀\n中b';
function seed(count){
    const doc=createDocument('a',initial),ops=doc.operations();
    for(let i=0;i<count;i+=2){
        const clock=i+2;
        ops.push({actor:'a',clock,kind:'replace',ranges:[],after:'seed:1:0',runs:[{text:'x',marks:{}}]},
                 {actor:'a',clock:clock+1,kind:'replace',ranges:[['a:'+clock+':0',1]],after:'seed:1:0',runs:[]});
    }
    doc.receive(ops.slice(1));
    assert.equal(doc.text,initial);
    return doc;
}
function run(count,mode,n){
    const doc=seed(count),peer=mode==='peer'?openDocument('b',doc.serialize()):null;
    const originalEnd=doc.cursor(doc.length);
    let notifications=0;
    doc.subscribe(()=>{notifications++});
    global.gc?.();
    const start=performance.now();
    for(let i=0;i<n;i++){
        const phase=i%4;
        const op=mode==='history'&&phase>=2?(phase===2?doc.undo():doc.redo()):doc.replace(1,1+(i%2),i%2?'':'🎵');
        assert.equal(op.clock,count+2+i);
        const expected=i%2?initial:'a🎵😀\n中b';
        assert.equal(doc.text,expected);
        assert.equal(doc.byteAt(doc.length),i%2?10:14);
        assert.equal(doc.resolve(originalEnd).head,doc.length);
        if(peer){assert.equal(peer.receive([op]),1);assert.equal(peer.text,expected);}
    }
    const ms=performance.now()-start;
    assert.equal(notifications,n);
    const archive=doc.serialize();
    assert.equal(doc.operations().length,count+n+1);
    const restored=openDocument('a',archive);
    assert.equal(restored.text,initial);
    assert.equal(restored.serialize(),archive);
    assert.equal(restored.undo().kind,'toggle');
    assert.equal(restored.text,'a🎵😀\n中b');
    if(peer)assert.equal(peer.serialize(),archive);
    const checkpoint=compactDocument(doc);
    assert.deepEqual(openDocument('b',checkpoint).blocks(),doc.blocks());
    return {count,mode,steps:n,ms,bytes:Buffer.byteLength(archive),checkpointBytes:Buffer.byteLength(checkpoint)};
}
for(const mode of ['replace','history','peer'])run(8,mode,40);
for(const size of sizes){
    assert(Number.isSafeInteger(size)&&size>=0&&size%2===0);
    for(const mode of ['replace','history','peer'])console.log(JSON.stringify(run(size,mode,steps)));
}
