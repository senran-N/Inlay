import type {Operation} from 'inlay:rich';
import {test,expect} from 'inlay:test';
import {createDocument,RichEditor} from 'inlay:rich';
const doc=createDocument('writer','a😀\n中b');
const ops:Operation[]=[];
for(let i=0;i<1000;i+=2){
 const clock=i+2;
 ops.push({actor:'writer',clock,kind:'replace',ranges:[],after:'seed:1:0',runs:[{text:'x',marks:{}}]},
 {actor:'writer',clock:clock+1,kind:'replace',ranges:[['writer:'+clock+':0',1]],after:'seed:1:0',runs:[]});
}
doc.receive(ops);
export function render(){return <Col cls="w-full h-full bg-surface"><RichEditor id="editor" document={doc} height={480}/></Col>}
test('edit after a restored history',async t=>{
 await t.settle();await t.click({id:'editor'});await t.key('Home',{ctrl:true});await t.key('ArrowRight');
 for(let i=0;i<16;i++){
  await t.type(null,'x');expect(doc.text).toBe('ax😀\n中b');
  await t.key('Backspace');expect(doc.text).toBe('a😀\n中b');
 }
 for(let i=0;i<32;i++){
  await t.key('z',{ctrl:true});expect(doc.text).toBe(i%2?'a😀\n中b':'ax😀\n中b');
 }
 expect((await t.frame(12)).idleJsTicks).toBe(0);
});
