import {test,expect} from 'inlay:test';
import {createDocument,RichEditor} from 'inlay:rich';
const text='line ab\n'.repeat(10000);
const doc=createDocument('writer',text);
doc.format(3,6,{bold:true});
export function render(){return <Col cls="w-full h-full bg-surface"><RichEditor id="editor" document={doc} height={480}/></Col>}
test('edit dense paragraphs',async t=>{
 await t.settle();await t.click({id:'editor'});await t.key('Home',{ctrl:true});
 for(let i=0;i<8;i++){await t.type(null,'x');expect(doc.length).toBe(text.length+1);await t.key('Backspace');expect(doc.length).toBe(text.length);}
 expect(doc.marksAt(3).bold).toBeTruthy();expect(doc.marksAt(6).bold).toBeFalsy();
 expect(doc.text===text).toBeTruthy();expect((await t.frame(12)).idleJsTicks).toBe(0);
});
