import {test,expect} from 'inlay:test';
import {createDocument,RichEditor} from 'inlay:rich';
// Same 2x2 table; the UI merges C with the cell to its right, then splits it.
const doc=createDocument('local');
doc.insertObject(0,'table',[['A','B'],['C','D']]);
const cells=()=>doc.marksAt(0).table!;
export function render(){return <Col cls="w-full h-full p-3 gap-2 bg-surface"><RichEditor document={doc} id="story" height={360}/></Col>}
test('merge and split C and D through UI buttons',async t=>{
 await t.settle();
 await t.click({role:'StaticText',text:'C'});await t.settle();
 await t.click({id:'story-mergeRight'});await t.settle();
 expect(cells()[1][0]).toContain('C D');expect(cells()[1][1]).toBe('\uE000');
 expect((await t.get({id:'story-attribute'})).value).toBe('C D');
 await t.click({id:'story-cancel'});await t.settle();
 const merged=await t.get({id:'story-cells-c1-0'}),normal=await t.get({id:'story-cells-c0-0'});
 expect(merged.bounds.w).toBeGreaterThan(normal.bounds.w*1.7);
 await t.click({role:'StaticText',text:'C D'});await t.settle();
 expect((await t.get({id:'story-attribute'})).value).toBe('C D');
 await t.click({id:'story-splitCell'});await t.settle();
 expect(cells()[0]).toEqual(['A','B']);expect(cells()[1]).toEqual(['C D','']);
 expect((await t.frame(12)).idleJsTicks).toBe(0);
});
