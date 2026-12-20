import {test,expect} from 'inlay:test';
import {createDocument,RichEditor} from 'inlay:rich';
const doc=createDocument('s','a😀\n中b');
export function render(){return <Col cls="w-full h-full bg-surface"><RichEditor id="edit" document={doc} height={430}/></Col>}
test('continuous input and selective undo',async t=>{
 await t.settle();await t.click({id:'edit'});await t.key('Home',{ctrl:true});await t.key('ArrowRight');
 for(let epoch=0;epoch<10;epoch++){
  for(let n=0;n<25;n++){
   await t.type(null,'x');expect(doc.text).toBe('ax😀\n中b');
   await t.key('Backspace');expect(doc.text).toBe('a😀\n中b');
  }
  for(let n=0;n<50;n++){
   await t.key('z',{ctrl:true});expect(doc.text).toBe(n%2?'a😀\n中b':'ax😀\n中b');
  }
  const info=await t.frame(12);expect(info.idleJsTicks).toBe(0);
  await t.metric('epoch',epoch+1);
 }
 expect(doc.revision).toBe(1001);
});
