import {test,expect} from 'inlay:test';
import {createDocument,openDocument,RichEditor} from 'inlay:rich';
const doc=createDocument('local');
doc.insertObject(0,'table',[['作者','进度'],['林','待审'],['苏','排版']]);
const peer=openDocument('peer',doc.serialize());
const cells=(i=0)=>doc.marksAt(i).table!;
export function render(){return <Col cls="w-full h-full p-3 gap-2 bg-surface">
 <RichEditor document={doc} id="story" height={354}/>
</Col>}
test('edit an individual cell through native Table while a peer inserts a row',async t=>{
 await t.settle();await t.click({role:'StaticText',text:'待审'});await t.settle();
 expect((await t.get({id:'story-attribute'})).value).toBe('待审');
 await t.key('a',{ctrl:true});await t.type(null,'定稿🌊');await t.settle();
 peer.insertAxis(0,'row',1);peer.editCells(0,[{row:2,column:0,value:'林岚'}]);
 doc.receive(peer.operations().reverse());await t.settle();
 expect((await t.get({id:'story-address'})).label).toContain('3 行');
 await t.click({id:'story-apply'});await t.settle();
 expect(doc.length).toBe(1);expect(cells()[2]).toEqual(['林岚','定稿🌊']);
 await t.click({id:'story-undo'});await t.settle();expect(cells()[2]).toEqual(['林岚','待审']);
 await t.click({id:'story-redo'});await t.settle();expect(cells()[2][1]).toBe('定稿🌊');
 await t.click({role:'StaticText',text:'林岚'});await t.settle();
 await t.click({id:'story-addColumn'});await t.settle();
 expect(cells()[2]).toEqual(['林岚','','定稿🌊']);
 await t.click({role:'StaticText',text:'排版'});await t.settle();
 await t.click({id:'story-dropRow'});await t.settle();expect(cells().length).toBe(3);
 await t.click({id:'story-undo'});await t.settle();expect(cells()[3][2]).toBe('排版');
 expect((await t.frame(12)).idleJsTicks).toBe(0);
});
test('reject a stale same-cell draft without overwriting the other author',async t=>{
 await t.click({role:'StaticText',text:'排版'});await t.settle();
 await t.key('a',{ctrl:true});await t.type(null,'本地草稿');await t.settle();
 peer.receive(doc.operations());peer.editCells(0,[{row:3,column:2,value:'校对'}]);doc.receive(peer.operations());await t.settle();
 await t.click({id:'story-apply'});await t.settle();
 expect((await t.get({id:'story-error'})).label).toContain('其他作者');
 expect((await t.get({id:'story-attribute'})).value).toBe('本地草稿');
 expect(cells()[3][2]).toBe('校对');
 await t.click({id:'story-cancel'});await t.settle();
});
test('edit the second table in document order, then undo in layout view',async t=>{
 doc.replace(doc.length,doc.length,'\n试印安排\n');
 doc.insertObject(doc.length,'table',[['时间','校样'],['周四','印厂']]);await t.settle();
 await t.click({id:'story-preview'});await t.settle();
 const label=await t.get({role:'StaticText',text:'试印安排'});
 const second=await t.get({role:'StaticText',text:'印厂'});
 expect(second.bounds.y).toBeGreaterThan(label.bounds.y);
 await t.click({id:second.id});await t.settle();
 expect((await t.find({id:'story-attribute'})).found).toBeTruthy();
 expect((await t.get({id:'story-attribute'})).value).toBe('印厂');
 expect((await t.get({id:'story-address'})).label).toContain('第 2 行 · 第 2 列');
 await t.key('a',{ctrl:true});await t.type(null,'工作室');await t.key('Enter');await t.settle();
 expect(cells(doc.length-1)[1][1]).toBe('工作室');
 expect(cells()[3][2]).toBe('校对');
 await t.click({id:'story-undo'});await t.settle();
 expect(cells(doc.length-1)[1][1]).toBe('印厂');
 await t.click({id:'story-redo'});await t.settle();
 expect((await t.get({role:'StaticText',text:'工作室'})).found).toBeTruthy();
 expect((await t.frame(12)).idleJsTicks).toBe(0);
});