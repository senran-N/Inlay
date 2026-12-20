import assert from 'node:assert/strict';
import {createSchema,createDocument,openDocument,connectDocument,fromHTML,fromMarkdown} from '../src/modules/rich.mjs';
const schema=createSchema({blocks:['callout','pull-quote']});
assert.deepEqual(schema.custom,['callout','pull-quote']);
for(const bad of [{blocks:['Bad']},{blocks:['callout','callout']},{blocks:['paragraph']},{blocks:['__proto__']},{blocks:'callout'}])
    assert.throws(()=>createSchema(bad),RangeError);
{
    const a=createDocument('a','提示正文\n普通段落',schema),b=createDocument('b','提示正文\n普通段落',schema);
    const format=a.block(0,4,'callout');
    assert.equal(format.kind,'format');assert.deepEqual(format.format,{block:'callout'});
    assert.equal(a.blocks()[0].type,'callout');assert.equal(a.blocks()[1].type,'paragraph');
    assert.equal(a.schema().blocks.includes('callout'),true);
    b.receive([format]);assert.deepEqual(b.blocks(),a.blocks());
    const saved=a.serialize();assert.deepEqual(JSON.parse(saved).blocks,['callout','pull-quote']);
    const restored=openDocument('restored',saved);assert.deepEqual(restored.blocks(),a.blocks());
    assert.deepEqual(restored.schema(),a.schema());
    assert.throws(()=>createDocument('plain','x').block(0,1,'callout'));
    assert.throws(()=>a.block(0,1,'missing'),/Invalid document attribute/);
    assert.throws(()=>a.receive([{...format,actor:'remote',clock:4,format:{block:'not-in-schema'}}]));
    a.undo();assert.equal(a.blocks()[0].type,'paragraph');a.redo();assert.equal(a.blocks()[0].type,'callout');
    const channel=connectDocument(a,msg=>{if(msg.kind==='ops')b.receive(msg.ops);});
    channel.sync();assert.deepEqual(b.blocks(),a.blocks());channel.close();
}
{
    const d=createDocument('outline','第一层\n第二层\n第三层');
    d.block(0,d.length,'bullet');d.setIndent(4,7,1);d.setIndent(8,11,2);
    const blocks=d.blocks();
    assert.deepEqual(blocks.map(b=>b.indent||0),[0,1,2]);
    assert.equal(d.paragraph(4).indent,1);
    assert.equal(d.paragraph(0).indent,undefined);
    assert.throws(()=>d.setIndent(0,1,9));assert.throws(()=>d.setIndent(0,1,1.5));
    assert.throws(()=>d.receive([{actor:'bad',clock:9,kind:'format',ranges:[['seed:1:0',1]],format:{indent:9}}]));
    for(const copy of [openDocument('restored',d.serialize()),fromHTML('html',d.html()),fromMarkdown('md',d.markdown())]){
        assert.deepEqual(copy.blocks(),blocks);
    }
    assert.match(d.html(),/data-indent="2"/);
    assert.match(d.markdown(),/^ {4}- 第三层$/m);
    assert.throws(()=>fromHTML('bad','<p data-indent="9">x</p>'));
    assert.throws(()=>fromHTML('bad','<ul><li data-indent="2" data-indent="1">x</li></ul>'));
    d.undo();assert.deepEqual(d.blocks().map(b=>b.indent||0),[0,1,0]);d.redo();assert.equal(d.blocks()[2].indent,2);
}
console.log('PASS custom block schema, isolation, snapshot restore and collaboration, nested block indentation');