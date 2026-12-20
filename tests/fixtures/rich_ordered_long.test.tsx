import {test,expect} from 'inlay:test';
import {createDocument,RichEditor} from 'inlay:rich';
const text='line ab\n'.repeat(100000);
const doc=createDocument('writer');
doc.replace(0,0,text,{block:'ordered',bold:true});
export function render(){return <Col cls="w-full h-full bg-surface"><RichEditor id="editor" document={doc} readOnly height={480}/></Col>}
test('virtual preview scrolls to the last item of a 100,000-line formatted list',async t=>{
 await t.settle();expect(doc.paragraph(8).type).toBe('ordered');
 expect((await t.find({role:'StaticText',text:'line ab'})).found).toBeTruthy();
 await t.scroll({id:'editor-reader'},0,-5000000,12);await t.settle();
 expect((await t.find({role:'StaticText',text:'99999.  line ab'})).found).toBeTruthy();
 const idle=await t.frame(12);expect(idle.idleJsTicks).toBe(0);expect(idle.nodeCount).toBeLessThan(300);
});
