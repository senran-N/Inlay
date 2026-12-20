import assert from 'node:assert/strict';
import {createSchema,createDocument,openDocument,fromHTML,fromMarkdown,compactDocument} from '../src/modules/rich.mjs';
const schema=createSchema({blocks:['section','callout'],tree:{
    document:['paragraph','section','callout'],section:['paragraph','callout'],callout:['paragraph']
}});
assert.deepEqual(schema.tree.document,['paragraph','section','callout']);
for(const bad of [
    {tree:[]},{tree:{ghost:['paragraph']}},{tree:{document:['ghost']}},{tree:{document:'paragraph'}}
])assert.throws(()=>createSchema({blocks:['section'],...bad}),RangeError);
{
    const d=createDocument('author','根\n子\n孙',schema);
    d.block(0,1,'section');d.setIndent(2,3,1);d.block(2,3,'callout');d.setIndent(4,5,2);
    const tree=d.tree();
    assert.equal(tree.length,1);assert.equal(tree[0].type,'section');
    assert.equal(tree[0].children.length,1);assert.equal(tree[0].children[0].type,'callout');
    assert.equal(tree[0].children[0].children[0].runs[0].text,'孙');
    const before=d.serialize();
    assert.throws(()=>d.setIndent(4,5,3),/missing parent/);
    assert.throws(()=>d.block(4,5,'section'),/not allowed under callout/);
    assert.equal(d.serialize(),before);
    const loose=createDocument('peer','根\n子\n孙');
    const bad=loose.setIndent(0,1,1); // first block has no parent at depth 0
    assert.throws(()=>d.receive([bad]),/missing parent/);
    assert.equal(d.serialize(),before);
    assert.deepEqual(openDocument('copy',before).tree(),tree);
    const plain=createDocument('plain','根\n子');plain.block(0,plain.length,'bullet');plain.setIndent(2,3,1);
    assert.deepEqual(fromHTML('html',plain.html()).tree(),plain.tree());
    assert.deepEqual(fromMarkdown('md',plain.markdown()).tree(),plain.tree());
    const packed=JSON.parse(compactDocument(d));assert.equal(packed.tree.callout[0],'paragraph');
    const restored=openDocument('compact',JSON.stringify(packed));assert.deepEqual(restored.tree(),tree);
    const peer=openDocument('peer',before);
    d.setIndent(4,5,1);
    peer.receive(d.operations());assert.equal(peer.tree()[0].children[1].runs[0].text,'孙');
}
console.log('PASS tree schema constraints, atomic local and remote rejection, tree projection and snapshot round trips');