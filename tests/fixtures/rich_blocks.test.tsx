import {test,expect} from 'inlay:test';
import {createSchema,createDocument,openDocument,RichBlocks} from 'inlay:rich';
const schema=createSchema({blocks:['callout']});
const doc=createDocument('local','初始卡片\n普通段落',schema);
doc.block(0,4,'callout');
const long='卡片正文'.repeat(55);
export function render(){return <Col cls="w-full h-full bg-surface p-4">
 <RichBlocks id="canvas" document={doc} height={500} minBlockHeight={36} maxBlockHeight={400}
  nodeViews={{callout:({text,update,editable})=><Col cls="w-full gap-1 p-3 bg-wash-accent" radius={8}>
   <Text id="card-title" cls="type-caption text-secondary">可编辑卡片</Text>
   <Input id="card-input" ariaLabel="卡片正文" cls="w-full min-w-0" multiline wordWrap autoGrow minHeight={48} maxHeight={360} value={text} readOnly={!editable} onChange={v=>update?.(v)}/>
   <Button id="card-append" onClick={()=>update?.(long+'！')}>载入长文</Button>
  </Col>}}/>
</Col>}
test('edit arbitrary-height custom nodes in place and combine with standard blocks',async t=>{
 await t.settle();
 expect((await t.get({id:'card-input'})).value).toBe('初始卡片');
 expect((await t.get({id:'canvas-block-1'})).value).toBe('普通段落');
 const first=(await t.get({id:'card-input'})).bounds;
 const paragraphBefore=(await t.get({id:'canvas-block-1'})).bounds;
 await t.click({id:'card-input'});await t.key('a',{ctrl:true});await t.type(null,long);await t.settle();
 expect(doc.blocks()[0].runs.map(r=>r.text).join('')).toBe(long);
 expect(doc.blocks()[1].runs.map(r=>r.text).join('')).toBe('普通段落');
 const grown=(await t.get({id:'card-input'})).bounds;
 expect(grown.h).toBeGreaterThan(first.h+30);
 expect((await t.get({id:'canvas-block-1'})).bounds.y).toBeGreaterThan(paragraphBefore.y+30);
 await t.click({id:'card-append'});await t.settle();
 expect(doc.blocks()[0].runs.map(r=>r.text).join('')).toBe(long+'！');
 await t.click({id:'canvas-undo'});await t.settle();expect(doc.blocks()[0].runs.map(r=>r.text).join('')).toBe(long);
 await t.click({id:'canvas-redo'});await t.settle();expect(doc.blocks()[0].runs.map(r=>r.text).join('')).toBe(long+'！');
 const restored=openDocument('reader',doc.serialize());expect(restored.blocks()).toEqual(doc.blocks());
 await t.click({id:'canvas-block-1'});await t.key('a',{ctrl:true});await t.type(null,'改后段落');await t.settle();
 expect(doc.blocks()[1].runs.map(r=>r.text).join('')).toBe('改后段落');
 await t.click({id:'canvas-undo'});await t.settle();expect(doc.blocks()[1].runs.map(r=>r.text).join('')).toBe('普通段落');
 await t.click({id:'canvas-redo'});await t.settle();expect(doc.blocks()[1].runs.map(r=>r.text).join('')).toBe('改后段落');
 expect((await t.frame(12)).idleJsTicks).toBe(0);
});
