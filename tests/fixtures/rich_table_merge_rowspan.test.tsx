import {test,expect} from 'inlay:test';
import {createDocument,fromHTML,RichView} from 'inlay:rich';
const doc=createDocument('rowspan');
doc.insertObject(0,'table',[['A','B','C'],['D','E','F'],['G','H','I']]);
doc.mergeCells(0,0,0,1,0);
export function render(){return <Col cls="w-full h-full p-4 bg-surface"><RichView document={doc} onEditCell={()=>{}}/></Col>}
test('rowspan merged cell renders two native rows tall',async t=>{
 await t.settle();
 const tall=await t.get({id:'layout-table-0-c0-0'});
 const side=await t.get({id:'layout-table-0-c0-1'});
 expect(tall.bounds.h).toBeGreaterThan(side.bounds.h*1.7);
 expect(tall.bounds.w).toBeLessThan(side.bounds.w*2.2);
 expect(doc.html()).toContain('<th rowspan="2">A D</th>');
 expect(doc.html()).toContain('<th>B</th>');
 const restored=fromHTML('copy',doc.html());
 expect(JSON.stringify(restored.marksAt(0).table)).toBe(JSON.stringify(doc.marksAt(0).table));
expect((await t.frame(12)).idleJsTicks).toBe(0);
});
