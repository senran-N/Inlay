import assert from 'node:assert/strict';
import {createSchema,createTreeDocument,openDocument} from '../src/modules/rich.mjs';
const schema=createSchema({blocks:['section','callout'],tree:{
    document:['section','paragraph','callout'],section:['paragraph','callout'],callout:['paragraph']
}});
const initial=[
    {type:'section',text:'S',children:[{type:'callout',text:'C',children:[{type:'paragraph',text:'P'}]}]},
    {type:'section',text:'T',children:[{type:'callout',text:'D',children:[]}]}
];
assert.throws(()=>createTreeDocument('bad',schema,[{type:'callout',text:'x',children:[{type:'callout',text:'y'}]}]));
const doc=createTreeDocument('a',schema,initial);
let tree=doc.tree();
assert.equal(tree[0].id,'seed:1');assert.equal(tree[0].children[0].id,'seed:2');
assert.equal(tree[0].children[0].children[0].id,'seed:3');assert.equal(tree[1].id,'seed:4');
// Cross-parent subtree move preserves every descendant ID.
doc.move('seed:2','seed:4',0);
tree=doc.tree();
assert.deepEqual(tree.map(n=>n.id),['seed:1','seed:4']);
assert.deepEqual(tree[1].children.map(n=>n.id),['seed:2','seed:5']);
assert.deepEqual(tree[1].children[0].children.map(n=>n.id),['seed:3']);
// Schema rejection, cycle rejection and index rejection are atomic.
const before=doc.serialize();
assert.throws(()=>doc.move('seed:2','seed:3',0),/own subtree/);
assert.throws(()=>doc.move('seed:1','seed:2',0),/not allowed under callout/);
assert.throws(()=>doc.move('seed:4','seed:2',0),/own subtree/);
assert.throws(()=>doc.move('seed:3','seed:1',5),/outside parent/);
assert.throws(()=>doc.move('seed:1','missing',0),/Missing new tree parent/);
assert.throws(()=>doc.insert('seed:3',0,'callout','x'),/not allowed under paragraph/);
assert.throws(()=>doc.insert('root',0,'unknown','x'));
assert.equal(doc.serialize(),before);
// Cut returns a detached subtree and remove; paste remaps IDs in one transaction.
const clip=doc.cut('seed:2');
assert.equal(clip.type,'callout');assert.equal(clip.children[0].text,'P');assert.equal('id' in clip,false);
assert.equal(doc.tree().some(n=>n.children.some(c=>c.id==='seed:2')),false);
const afterCut=doc.serialize();
assert.throws(()=>doc.paste(clip,'seed:3',0),/Missing paste parent/);
assert.equal(doc.serialize(),afterCut);
const pasted=doc.paste(clip,'seed:1',0);
const inserted=doc.tree()[0].children.find(c=>c.text==='C');
assert.equal(inserted.id,'a:'+pasted.clock);assert.equal(inserted.children[0].id,'a:'+pasted.clock+'.0');
assert.notEqual(inserted.id,'seed:2');assert.deepEqual(clip.children[0].text,'P');
const rootClip=doc.cut('seed:4');
assert.equal(rootClip.children.length,1);
const pasted2=doc.paste(rootClip,'root',1);assert.equal(doc.tree()[1].type,'section');assert.equal(doc.tree()[1].id,'a:'+pasted2.clock);
// Snapshot restore and undo.
const restored=openDocument('copy',doc.serialize()).treeDocument();assert.deepEqual(restored.tree(),doc.tree());
// Two replicas and remote batch atomic validation.
const a=createTreeDocument('a',schema,initial),b=createTreeDocument('b',schema,initial);
const valid=a.move('seed:2','seed:4',0);
const c=createTreeDocument('c',schema,initial),badSource=c.move('seed:2','seed:4',0);
const bad={actor:'evil',clock:90,kind:'move',id:'seed:1',parent:'seed:2',index:0};
const stable=b.serialize();
assert.throws(()=>b.receive([valid,bad]),/not allowed under callout/);
assert.equal(b.serialize(),stable); // no partial delivery
assert.equal(b.receive([valid]),1);assert.deepEqual(b.tree(),a.tree());
assert.equal(b.receive([valid,valid]),0);assert.deepEqual(b.tree(),a.tree());
assert.throws(()=>b.receive([{...valid,index:1}]),/collision/);
assert.throws(()=>b.receive([{actor:'x',clock:-1,kind:'remove',id:'seed:1'}]));
{
    const base=initial;
    const da=createTreeDocument('a',schema,base),db=createTreeDocument('b',schema,base),dc=createTreeDocument('c',schema,base);
    const moveA=da.move('seed:2','seed:4',0);
    const moveB=db.move('seed:5','seed:1',0);
    const insertC=dc.insert('seed:1',0,'paragraph','N');
    assert.equal(moveA.clock,6);assert.equal(moveB.clock,6);assert.equal(insertC.clock,6);
    const peers=['x','y','z'].map(actor=>createTreeDocument(actor,schema,base));
    peers[0].receive([insertC,moveA,moveB]);
    peers[1].receive([moveB,insertC]);          // moveA delayed
    peers[2].receive([moveA,moveA]);            // moveB/C delayed and duplicated
    assert.notDeepEqual(peers[0].tree(),peers[1].tree());
    peers[1].receive([moveA]);peers[2].receive([moveB,insertC,moveB]);peers[0].receive([moveB,insertC]);
    for(const peer of peers.slice(1)){assert.deepEqual(peer.tree(),peers[0].tree());assert.equal(peer.serialize(),peers[0].serialize());}
    const root=peers[0].tree();
    assert.deepEqual(root[0].children.map(c=>c.text),['N','D']);
    assert.deepEqual(root[1].children.map(c=>c.id),['seed:2']);
    assert.equal(root[0].children[1].id,'seed:5');
    assert.equal(root[1].children[0].children[0].id,'seed:3');
    const reopened=openDocument('r',peers[0].serialize()).treeDocument();assert.deepEqual(reopened.tree(),root);
}
{
    const cycle=createSchema({blocks:['section'],tree:{document:['section'],section:['section']}});
    const shape=[{type:'section',text:'one'},{type:'section',text:'two'}];
    const a=createTreeDocument('a',cycle,shape),b=createTreeDocument('b',cycle,shape);
    const underAB=a.move('seed:2','seed:1',0);
    const underBA=b.move('seed:1','seed:2',0);
    a.receive([underBA]);b.receive([underAB]);
    assert.equal(a.serialize(),b.serialize());assert.deepEqual(a.tree(),b.tree());
    assert.equal(a.tree().length,1);assert.equal(a.tree()[0].text,'one');assert.equal(a.tree()[0].children[0].text,'two');
    a.receive([underBA]);b.receive([underAB]);assert.equal(a.serialize(),b.serialize());
}
{
    const pendingSchema=createSchema({blocks:['section','callout'],tree:{document:['section','paragraph','callout'],section:['paragraph','callout'],callout:['paragraph']}});
    const base=[{type:'section',text:'S',children:[]}];
    const writer=createTreeDocument('a',pendingSchema,base);
    const insert=writer.insert('seed:1',0,'paragraph','X');
    const move=writer.move(insert.id,'root',0);
    const late=createTreeDocument('b',pendingSchema,base);
    assert.equal(move.id,'a:2');assert.equal(move.clock,3);
    late.receive([move]);
    assert.deepEqual(late.tree(),base.map(n=>({...n,id:'seed:1',children:[]})));
    assert.equal(late.receive([insert]),1);
    assert.deepEqual(late.tree(),writer.tree());
    assert.equal(late.serialize(),writer.serialize());
    // A snapshot carrying an unresolved dependency replays after another replica supplies it.
    const early=createTreeDocument('c',pendingSchema,base);early.receive([move]);
    const restored=openDocument('d',early.serialize()).treeDocument();
    assert.equal(restored.tree().length,1);
    restored.receive([insert]);assert.deepEqual(restored.tree(),writer.tree());
    // Missing parent insert, child insert and missing-node removal all wait for their dependencies.
    const nestedSchema=createSchema({blocks:['section','callout'],tree:{document:['section','paragraph','callout'],section:['callout'],callout:['paragraph'],paragraph:[]}});
    const w=createTreeDocument('w',nestedSchema,base);
    const parent=w.insert('seed:1',0,'callout','C');
    const child=w.insert(parent.id,0,'paragraph','P');
    const remove=w.remove(child.id);
    const r=createTreeDocument('r',nestedSchema,base);
    r.receive([child,remove,parent]);
    assert.deepEqual(r.tree(),w.tree());
    const missing=w.remove(parent.id);
    const r2=createTreeDocument('r2',nestedSchema,base);
    r2.receive([missing]);assert.deepEqual(r2.tree(),base.map(n=>({...n,id:'seed:1',children:[]})));
    const prod=createTreeDocument('prod',nestedSchema,base);
    const insP=prod.insert('seed:1',0,'callout','C'),remP=prod.remove(insP.id);
    const r3=createTreeDocument('r3',nestedSchema,base);
    r3.receive([remP]);assert.equal(r3.tree()[0].children.length,0);
    r3.receive([insP]);assert.equal(r3.tree()[0].children.length,0);
    assert.deepEqual(r3.tree(),prod.tree());assert.equal(r3.serialize(),prod.serialize());
    // Fatal schema errors are never parked as pending.
    const badOps=createTreeDocument('bad',nestedSchema,base);const invalidBad=badOps.insert('root',0,'paragraph','P');
    const victim=createTreeDocument('v',nestedSchema,base);
    // paragraph is allowed under document, but paragraph cannot contain a callout; make an invalid child after it exists.
    victim.receive([invalidBad]);
    const stable=victim.serialize();
    const wrong={actor:'evil',clock:20,kind:'insert',id:'evil:20',parent:invalidBad.id,index:0,type:'callout',text:'bad'};
    assert.throws(()=>victim.receive([wrong]),/not allowed under paragraph/);
    assert.equal(victim.serialize(),stable);
}
console.log('PASS pending dependency queue replays out-of-order moves, inserts and removals and keeps fatal schema errors atomic');