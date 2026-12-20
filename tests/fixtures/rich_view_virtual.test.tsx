import {test,expect} from 'inlay:test';
import {createDocument,RichView} from 'inlay:rich';
const rows=Array.from({length:1500},(_,i)=>'段落🎵 '+String(i).padStart(6,'0')+': '+'אבג text '.repeat(6));
const doc=createDocument('bench',rows.join('\n'));
doc.replace(1,1,'😀\n');
doc.replace(1,3,'');
doc.undo();
doc.redo();
export function render(){return <Col cls="w-full h-full bg-surface"><RichView id="reader" document={doc} height={620}/></Col>}
test('virtual rows keep Unicode offsets after edits and scrolling to the tail',async t=>{
 expect(doc.text===rows.join('\n')).toBeTruthy();
 const tail=doc.length-Array.from(rows[1499]).length;
 expect(doc.paragraph(tail).index).toBe(1499);
 expect(doc.indexAt(doc.byteAt(tail))).toBe(tail);
 expect(doc.indexFromUnit(doc.unitAt(tail))).toBe(tail);
 await t.settle();
 const st=await t.frame(2);
 expect(st.nodeCount).toBeLessThan(300);
 expect((await t.find({role:'StaticText',text:rows[0]})).found).toBeTruthy();
 expect((await t.find({role:'StaticText',text:rows[1499]})).found).toBeFalsy();
 await t.scroll({id:'reader'},0,-200000,20);
 await t.settle();
 expect((await t.find({role:'StaticText',text:rows[1499]})).found).toBeTruthy();
 expect((await t.frame(12)).idleJsTicks).toBe(0);
});
