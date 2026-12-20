import assert from 'node:assert/strict';
import {createSchema,createDocument,openDocument,compactDocument,createTreeDocument} from '../src/modules/rich.mjs';
const schema=createSchema();
const base=createDocument('seedman','Alpha\nBeta',schema);
const baseJson=base.serialize();
const a=openDocument('a',baseJson),b=openDocument('b',baseJson);
const alpha=base.nodeTree()[0],beta=base.nodeTree()[1];
assert.equal(alpha.text,'Alpha');assert.equal(beta.text,'Beta');
assert.ok(alpha.id&&beta.id);
// Replica a edits the character CRDT; replica b concurrently moves the same
// TreeNode in the shared structural CRDT. Both operations live in one log.
const edit=a.replace(6,10,'BETA');
const view=b.treeDocument();
assert.equal(view.tree().length,2);
const move=view.move(beta.id,alpha.id,0);
assert.equal(move.kind,'move');
assert.equal(edit.clock,move.clock);
// Reversed and duplicated delivery converges both rich and tree projections.
a.receive([move,move]);b.receive([edit]);
assert.equal(a.serialize(),b.serialize());
const ta=a.nodeTree(),tb=b.nodeTree();
assert.equal(ta.length,1);assert.equal(tb.length,1);
assert.equal(ta[0].text,'Alpha');assert.equal(ta[0].children.length,1);
assert.equal(ta[0].children[0].text,'BETA');
assert.deepEqual(ta,tb);
assert.equal(a.blocks()[1].runs[0].text,'BETA');
// The tree view shares the exact rich replica log, version and history.
const aTree=a.treeDocument();
assert.equal(aTree.version,a.version);
assert.deepEqual(aTree.operations(),a.operations());
assert.ok(a.operations().some(o=>o.kind==='replace'));
assert.ok(a.operations().some(o=>o.kind==='move'));
// Character undo/redo propagates into the moved TreeNode and replays on peers.
a.undo();b.receive(a.operations());
assert.equal(b.nodeTree()[0].children[0].text,'Beta');
assert.equal(a.serialize(),b.serialize());
a.redo();b.receive(a.operations());
assert.equal(b.nodeTree()[0].children[0].text,'BETA');
// Structural undo/redo from replica b's tree view toggles the shared log.
const bTree=b.treeDocument();
const undone=bTree.undo();
assert.equal(undone.kind,'toggle');
assert.equal(bTree.tree().length,2);
a.receive(bTree.operations());
assert.deepEqual(a.nodeTree(),bTree.tree());
assert.equal(a.serialize(),b.serialize());
bTree.redo();a.receive(bTree.operations());
assert.equal(bTree.tree().length,1);
assert.equal(bTree.tree()[0].children[0].text,'BETA');
assert.deepEqual(a.nodeTree(),bTree.tree());
assert.equal(a.serialize(),b.serialize());
// Snapshot restore keeps both operation families and both projections.
const restored=openDocument('c',a.serialize());
assert.deepEqual(restored.blocks(),a.blocks());
assert.deepEqual(restored.nodeTree(),a.nodeTree());
assert.ok(openDocument('copy',a.serialize()).operations().some(o=>o.kind==='toggle'));
// Tree-only documents now use the same core: undo/redo are CRDT toggles and
// mixed rich operations can be received without corrupting tree materialization.
const treeView=a.treeDocument();
const inserted=treeView.insert('root',0,'paragraph','Inserted');
assert.equal(inserted.kind,'insert');
assert.ok(aTree.tree().some(n=>n.text==='Inserted'));
const beforeTree=JSON.stringify(aTree.tree());
assert.equal(treeView.remove(inserted.id).kind,'remove');
assert.ok(!aTree.tree().some(n=>n.text==='Inserted'));
aTree.undo();assert.equal(JSON.stringify(aTree.tree()),beforeTree);
aTree.undo();
assert.ok(!aTree.tree().some(n=>n.text==='Inserted'));
// A structural move whose target TreeNode is created by a text edit that
// arrives later waits in the pending queue and replays after the character op.
const lineBase=createDocument('seedline','One\nTwo').serialize();
const d=openDocument('d',lineBase),e=openDocument('e',lineBase);
d.replace(3,3,'\nThree');
const dn=d.nodeTree(),three=dn.find(n=>n.text==='Three'),two=dn.find(n=>n.text==='Two');
assert.ok(three&&two);
const earlyMove=d.moveNode(three.id,two.id,0);
e.receive([earlyMove]);
assert.equal(e.nodeTree().length,2);
e.receive(d.operations());
assert.deepEqual(e.nodeTree(),d.nodeTree());
assert.equal(e.nodeTree().find(n=>n.text==='Two').children[0].text,'Three');
assert.equal(e.serialize(),d.serialize());
// Structural tree operations on a rich replica obey the same schema tree
// constraints and reject invalid moves atomically.
const strict=createSchema({blocks:['section'],tree:{document:['section','paragraph'],section:['paragraph'],paragraph:[]}});
const sd=createDocument('sd','S\nP',strict);
const [sn1,sn2]=sd.nodeTree();
assert.equal(sn1.type,'paragraph');
sd.block(0,1,'section');
const strictBefore=sd.serialize();
assert.throws(()=>sd.moveNode(sd.nodeTree()[0].id,sd.nodeTree()[1].id,0),/not allowed under paragraph/);
assert.equal(sd.serialize(),strictBefore);
// Compaction never drops structural operations from a mixed document.
const packed=JSON.parse(compactDocument(a));
const unpacked=openDocument('packed',JSON.stringify(packed));
assert.deepEqual(unpacked.nodeTree(),a.nodeTree());
assert.deepEqual(unpacked.blocks(),a.blocks());
// Tree-only replicas use the same toggle undo/redo and archive format.
const td=createTreeDocument('td',schema,[{type:'paragraph',text:'Root'}]);
const insTd=td.insert('root',0,'paragraph','Top');
assert.equal(td.tree().length,2);
const undoneTd=td.undo();assert.equal(undoneTd.kind,'toggle');assert.equal(td.tree().length,1);
const shared=openDocument('peer',td.serialize());
assert.equal(shared.serialize(),td.serialize());
assert.equal(shared.treeDocument().serialize(),shared.serialize());
const reopened=openDocument('peer',td.serialize()).treeDocument();
reopened.receive(td.operations());assert.deepEqual(reopened.tree(),td.tree());
td.redo();assert.equal(td.tree().length,2);assert.equal(td.tree()[0].text,'Top');
const round=openDocument('round',td.serialize()).treeDocument();assert.deepEqual(round.tree(),td.tree());
// Four-replica mixed stress: local character edits, tree moves, inserts and
// removals are merged with shuffled, duplicated and partially overlapping delivery.
{
  let seed=0x5eed1234;
  const rand=n=>{seed=(Math.imul(seed,1664525)+1013904223)>>>0;return seed%n;};
  const stressBase=createDocument('sbase','A\nB\nC').serialize();
  const peers=['p0','p1','p2','p3'].map(a=>openDocument(a,stressBase));
  const flatten=nodes=>nodes.flatMap(n=>[n,...flatten(n.children)]);
  for(const peer of peers){
    for(let i=0;i<25;i++){
      const action=rand(4);
      const nodes=flatten(peer.nodeTree());
      try{
        if(action===0||action===1){
          const at=peer.length?rand(peer.length+1):0;
          peer.replace(at,at,String.fromCharCode(97+rand(26)));
        }else if(action===2){
          const from=nodes[rand(nodes.length)];
          const parentSlot=rand(nodes.length+1);
          const parent=parentSlot===nodes.length?'root':nodes[parentSlot].id;
          peer.moveNode(from.id,parent,rand(3));
        }else{
          if(nodes.length>1&&rand(2))peer.removeNode(nodes[1+rand(nodes.length-1)].id);
          else peer.insertNode('root',rand(3),'paragraph','n'+i);
        }
      }catch(err){if(!(err instanceof RangeError))throw err;}
    }
  }
  const byKey=new Map();
  for(const peer of peers)for(const op of peer.operations())byKey.set(op.actor+':'+op.clock,op);
  const all=[...byKey.values()];
  for(let i=all.length-1;i>0;i--){const j=rand(i+1);[all[i],all[j]]=[all[j],all[i]];}
  for(const peer of peers){
    peer.receive(all);
    peer.receive(all.slice(0,Math.floor(all.length/2)).reverse());
  }
  const reference=peers[0];
  for(const peer of peers.slice(1)){
    assert.equal(peer.serialize(),reference.serialize());
    assert.deepEqual(peer.nodeTree(),reference.nodeTree());
  }
  const restored=openDocument('restored',reference.serialize());
  assert.deepEqual(restored.nodeTree(),reference.nodeTree());
  assert.deepEqual(restored.blocks(),reference.blocks());
}
console.log('PASS unified rich/tree CRDT shares one op log, tree projection, concurrent move+text merge, undo/redo replay and snapshot restore');
