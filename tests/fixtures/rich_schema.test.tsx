import {test,expect} from 'inlay:test';
import {createSchema,createDocument,openDocument,RichEditor} from 'inlay:rich';
const schema=createSchema({blocks:['callout']});
const doc=createDocument('local','提示正文\n普通段落',schema);
const peer=openDocument('peer',doc.serialize());

export function render(){return <Col cls="w-full h-full bg-surface p-4 gap-3">
  <RichEditor id="story" document={doc} height={220} blockTools={[{type:'callout',label:'提示块'}]} plugins={[{key:'note',label:'批注',shortcut:{key:'m',mod:true,shift:true},run(ctx){
  if(ctx.from===ctx.to){ctx.notice('请先选择文字');return;}
  ctx.format(ctx.from,ctx.to,{highlight:'#f9df8b'});ctx.notice('高亮 '+ctx.from+'-'+ctx.to);
}}]}
    nodeViews={{callout:(props)=><Row cls="w-full gap-2 p-2 bg-wash-accent"><Text id="custom-callout" cls="type-body text-fg">{'提示卡片: '+props.text}</Text></Row>}}/>
</Col>}
test('custom block tools, schema snapshots and node views',async t=>{
  await t.settle();await t.click({id:'story'});await t.key('Home',{ctrl:true});await t.key('End',{shift:true});
  await t.click({id:'story-block-callout'});await t.settle();
  expect(doc.blocks()[0].type).toBe('callout');expect(doc.blocks()[1].type).toBe('paragraph');
  expect((await t.get({id:'story-style'})).label).toBe('提示块');
  expect(JSON.parse(doc.serialize()).blocks).toEqual(['callout']);
  peer.receive(doc.operations());expect(peer.blocks()[0].type).toBe('callout');
  await t.click({id:'story-preview'});await t.settle();
  expect((await t.get({id:'custom-callout'})).label).toBe('提示卡片: 提示正文');
  expect((await t.get({role:'StaticText',text:'普通段落'})).found).toBeTruthy();
  await t.click({id:'story-edit'});await t.settle();
  await t.click({id:'story-undo'});await t.settle();expect(doc.blocks()[0].type).toBe('paragraph');
  await t.click({id:'story-redo'});await t.settle();expect(doc.blocks()[0].type).toBe('callout');
  expect((await t.frame(12)).idleJsTicks).toBe(0);
});
test('plugin buttons and keyboard shortcuts use the shared transaction path',async t=>{
  await t.settle();await t.click({id:'story'});await t.key('a',{ctrl:true});
  await t.key('m',{ctrl:true,shift:true});await t.settle();
  expect(doc.marksAt(1).highlight).toBe('#f9df8b');
  expect((await t.get({id:'story-error'})).label).toBe('高亮 0-9');
  await t.click({id:'story-undo'});await t.settle();expect(doc.marksAt(1).highlight===undefined).toBeTruthy();
  await t.click({id:'story-redo'});await t.settle();expect(doc.marksAt(1).highlight).toBe('#f9df8b');
  await t.click({id:'story'});await t.key('a',{ctrl:true});
  await t.click({id:'story-plugin-note'});await t.settle();
  expect((await t.get({id:'story-error'})).label).toBe('高亮 0-9');
  expect((await t.frame(12)).idleJsTicks).toBe(0);
});