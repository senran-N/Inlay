import {test,expect} from 'inlay:test';
import {createDocument,RichView} from 'inlay:rich';
const doc=createDocument('local');
doc.insertObject(0,'table',[['A','B'],...Array.from({length:10},(_,i)=>['K'+i,'V'+i])]);
export function render(){
 const [,refresh]=useState(0);
 return <Col cls="w-full h-full bg-surface">
  <Button id="merge" onClick={()=>{doc.mergeCells(0,0,0,0,1);refresh(1);}}>Merge header</Button>
  <RichView document={doc} onEditCell={()=>{}}/>
 </Col>;
}
test('resize columns after merging the header',async t=>{
 await t.settle();
 const widths=async()=>[(await t.get({id:'layout-table-0-c1-0'})).bounds.w,
                        (await t.get({id:'layout-table-0-c1-1'})).bounds.w];
 await t.click({id:'merge'});await t.settle();
 expect(doc.html()).toContain('<th colspan="2">A B</th>');
 const before=await widths();
 await t.dragBy({id:'layout-table-0-resizer-0'},80,0,10);
 await t.settle();
 const after=await widths();
 expect(after[0]).toBeGreaterThan(before[0]+40);
 expect(after[1]).toBeLessThan(before[1]-40);
 expect(doc.html()).toContain('<th colspan="2">A B</th>');
 expect((await t.frame(12)).idleJsTicks).toBe(0);
});
