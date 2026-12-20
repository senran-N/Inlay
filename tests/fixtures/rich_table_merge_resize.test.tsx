import {test,expect} from 'inlay:test';
import {createDocument,RichView} from 'inlay:rich';
const doc=createDocument('local');
doc.insertObject(0,'table',[['A','B'],['C','D']]);
doc.mergeCells(0,1,0,1,1);
export function render(){return <Col cls="w-full h-full p-4 bg-surface"><RichView document={doc} onEditCell={()=>{}}/></Col>}
test('merged table column resize drag changes native grid tracks',async t=>{
 await t.settle();
 const a0=await t.get({id:'layout-table-0-c0-0'}),b0=await t.get({id:'layout-table-0-c0-1'});
 const s0=await t.get({id:'layout-table-0-resizer-0'});
 expect(s0.found).toBeTruthy();
 const st=await t.dragBy({id:'layout-table-0-resizer-0'},120,0,10);
 await t.settle();expect(st.frames).toBeGreaterThan(0);
 const a1=await t.get({id:'layout-table-0-c0-0'}),b1=await t.get({id:'layout-table-0-c0-1'});
 expect(a1.bounds.w).toBeGreaterThan(a0.bounds.w*1.05);
 expect(b1.bounds.w).toBeLessThan(b0.bounds.w*0.95);
 expect(a1.bounds.w+b1.bounds.w).toBeGreaterThan(0);
 expect((await t.frame(12)).idleJsTicks).toBe(0);
});
