import {test,expect} from 'inlay:test';
import {createDocument,RichView} from 'inlay:rich';
const doc=createDocument('local');
doc.insertObject(0,'table',[['A','B'],['C','D']]);
doc.mergeCells(0,1,0,1,1);
export function render(){
 const [picked,setPicked]=useState('none');
 return <Col cls="w-full h-full p-4 gap-2 bg-surface">
 <RichView document={doc} onEditCell={(at,row,column)=>setPicked(row+','+column)}/>
 <Text id="picked">{picked}</Text>
 </Col>;
}
test('merged table renders native spans and remains clickable',async t=>{
 await t.settle();
 const merged=await t.get({id:'layout-table-0-c1-0'});
 const normal=await t.get({id:'layout-table-0-c0-0'});
 expect(merged.bounds.w).toBeGreaterThan(normal.bounds.w*1.7);
 expect(merged.bounds.h).toBeLessThan(normal.bounds.h*1.4);
 await t.click({id:'layout-table-0-c0-0'});await t.settle();
 expect((await t.get({id:'picked'})).label).toContain('0,0');
 await t.click({role:'StaticText',text:'C D'});await t.settle();
 expect((await t.get({id:'picked'})).label).toContain('1,0');
 expect((await t.frame(12)).idleJsTicks).toBe(0);
});
