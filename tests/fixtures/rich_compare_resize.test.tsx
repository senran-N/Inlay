import {test,expect} from 'inlay:test';
import {fromMarkdown,RichView} from 'inlay:rich';
const rows=Array.from({length:10},(_,i)=>'K'+i+' | V'+i).join('\n');
const md='| Key | Value |\n| --- | --- |\n'+rows.split('\n').map(r=>'| '+r+' |').join('\n')+'\n';
const doc=fromMarkdown('local',md);
export function render(){return <Col cls="w-full h-full bg-surface"><RichView document={doc} onEditCell={()=>{}}/></Col>}
test('dragging the header divider changes both column widths',async t=>{
 await t.settle();
 const widths=async()=>[(await t.get({id:'layout-table-0-header-0'})).bounds.w,
                        (await t.get({id:'layout-table-0-header-1'})).bounds.w];
 const before=await widths();
 await t.dragBy({id:'layout-table-0-resizer-0'},80,0,10);
 await t.settle();
 const after=await widths();
 expect(after[0]).toBeGreaterThan(before[0]+40);
 expect(after[1]).toBeLessThan(before[1]-40);
 expect((await t.frame(12)).idleJsTicks).toBe(0);
});
