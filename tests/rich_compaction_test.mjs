import assert from 'node:assert/strict';
import {createSchema,createDocument,openDocument,connectDocument,compactDocument} from '../src/modules/rich.mjs';
let seed=20261219;
const pick=n=>((seed=(Math.imul(seed,1664525)+1013904223)>>>0)%n);
const schema=createSchema({blocks:['callout']});
{
    const work=createDocument('author','第一段\n第二段\n第三段',schema);
    work.block(0,3,'callout');work.block(4,7,'bullet');work.setIndent(4,7,1);
    work.insertObject(work.length,'table',[['A','B'],['0','0']]);
    work.format(8,10,{bold:true,color:'#336699'});
    for(let i=0;i<80;i++)work.replace(work.length,work.length,'记录'+i+'。');
    const next=compactDocument(work),restored=openDocument('copy',next);
    assert.deepEqual(restored.blocks(),work.blocks());
    assert.deepEqual(restored.schema(),work.schema());
    assert.throws(()=>work.html());
    assert.throws(()=>work.markdown());
    const saved=restored.operations().length,old=work.operations().length;
    assert.ok(saved<=3&&old>60);
    console.log('complex checkpoint',old,'->',saved,'ops,',work.serialize().length,'->',next.length,'bytes');
}
{
    const secret=createDocument('victim','保留\nSECRET-TOKEN-991\n尾部');
    const hit=secret.search('SECRET-TOKEN-991')[0];secret.replace(hit.from,hit.to,'');
    const before=secret.serialize(),packed=compactDocument(secret);
    assert.equal(packed.includes('SECRET-TOKEN'),false);
    assert.ok(packed.length<before.length);
    const restored=openDocument('next',packed);assert.equal(restored.text,secret.text);assert.deepEqual(restored.blocks(),secret.blocks());
    assert.equal(restored.canUndo,false);
    restored.replace(0,0,'新');assert.equal(restored.canUndo,true);restored.undo();assert.equal(restored.text,secret.text);
    console.log('redaction checkpoint',before.length,'->',packed.length,'bytes; deleted token absent');
}
{
    const base=createDocument('bootstrap','协作长稿\n第二段\n第三段',schema);
    base.block(0,4,'callout');base.block(5,8,'bullet');base.setIndent(5,8,1);
    let snapshot=compactDocument(base);
    const actors=['a','b','c','d'];
    let replicas=actors.map(actor=>openDocument(actor,snapshot)),links=[],queue=[];
    let dropped=0,duplicated=0,delivered=0,operations=0,maxBefore=0,maxAfter=0;
    function attach(){
        queue=[];
        links=replicas.map((doc,i)=>connectDocument(doc,packet=>{
            for(let j=0;j<replicas.length;j++)if(j!==i)queue.push({to:j,packet:structuredClone(packet)});
        }));
    }
    function stepWorker(doc){
        const text=doc.text,chars=Array.from(text),n=chars.length,r=pick(10);
        if(r===0){doc.undo();return;}
        if(r===1){doc.redo();return;}
        if(r===2&&n>1){const a=pick(n),b=Math.min(n,a+1+pick(4));doc.format(a,b,{bold:!!pick(2),italic:!!pick(2),underline:!!pick(2)});return;}
        const a=pick(n+1),b=Math.min(n,a+pick(3));
        doc.replace(a,b,['甲','🌊','','\n','ok','备注',''][pick(7)]);
    }
    function deliver(limit,lossy){
        for(let k=0;k<limit&&queue.length;k++){
            if(lossy&&pick(5)===0){queue.splice(pick(queue.length),1);++dropped;continue;}
            const item=queue.splice(pick(queue.length),1)[0];
            links[item.to].receive(item.packet);++delivered;
            if(lossy&&pick(9)===0){queue.push({to:item.to,packet:structuredClone(item.packet)});++duplicated;}
        }
    }
    function reconnect(){
        for(const link of links)link.sync();
        let guard=0;
        while(queue.length&&guard++<100000){
            const item=queue.splice(pick(queue.length),1)[0];links[item.to].receive(item.packet);++delivered;
            if(pick(7)===0)queue.push({to:item.to,packet:structuredClone(item.packet)});
        }
        assert.ok(guard<100000,'sync exchange did not settle');
        for(let round=0;round<3;round++){
            for(const link of links)link.sync();
            let local=0;
            while(queue.length&&local++<10000){const item=queue.pop();links[item.to].receive(item.packet);++delivered;}
            assert.ok(local<10000,'sync reply did not settle');
        }
        assert.equal(queue.length,0);
    }
    attach();
    const epochs=12,perEpoch=120;
    for(let epoch=0;epoch<epochs;epoch++){
        const marker='SECRET-ERASE-'+epoch;
        replicas[0].replace(replicas[0].length,replicas[0].length,'\n'+marker);
        for(let s=0;s<perEpoch;s++){stepWorker(replicas[pick(replicas.length)]);++operations;deliver(3+pick(6),true);}
        for(const doc of replicas){
            const hits=doc.search(marker);
            for(let h=hits.length-1;h>=0;h--)doc.replace(hits[h].from,hits[h].to,'');
        }
        queue.length=0; // lose every queued packet, then recover through inventory exchange
        reconnect();
        const before=replicas.map(d=>d.serialize());
        for(const encoded of before)assert.equal(encoded,before[0]);
        assert.deepEqual(replicas[0].blocks(),replicas[replicas.length-1].blocks());
        const next=compactDocument(replicas[0]);
        assert.equal(next.includes('SECRET-ERASE-'),false);
        assert.ok(next.length<before[0].length);
        maxBefore=Math.max(maxBefore,before[0].length);maxAfter=Math.max(maxAfter,next.length);
        replicas=actors.map(actor=>openDocument(actor,next));
        attach();
        assert.equal(replicas[0].serialize(),next);
    }
    // New independent replicas opened from one checkpoint merge offline edits normally.
    const fresh=compactDocument(replicas[0]);
    const x=openDocument('x',fresh),y=openDocument('y',fresh);
    x.replace(0,0,'新纪元');y.replace(y.length,y.length,'尾注');
    x.receive(y.operations());y.receive(x.operations());
    assert.equal(x.serialize(),y.serialize());assert.equal(x.blocks()[0].runs[0].text.startsWith('新纪元'),true);
    x.undo();y.receive(x.operations());assert.equal(y.serialize(),x.serialize());
    console.log(JSON.stringify({epochs,operations,delivered,dropped,duplicated,maxBefore,maxAfter,actors:actors.length}));
}
console.log('PASS complex checkpoint, redaction, twelve lossy epochs and post-compaction recovery');