import {test,expect} from 'inlay:test';
import {createDocument,RichEditor} from 'inlay:rich';
const content=Array.from({length:200},(_,i)=>(`Paragraph ${String(i).padStart(6,'0')}: `+'ordinary text '.repeat(6)).slice(0,80)).join('\n');
const doc=createDocument('bench',content);
export function render(){return <Col cls="w-full h-full bg-surface"><RichEditor id="perf-editor" document={doc} height={620}/></Col>}
test('edit then undo forty times',async t=>{
 await t.settle();await t.click({id:'perf-editor'});await t.key('Home',{ctrl:true});for(let i=0;i<20;i++)await t.key('ArrowRight');
 for(let i=0;i<20;i++){
  await t.type(null,'x');
  expect(doc.length).toBe(content.length+1);
  expect(doc.text.slice(19,22)).toBe('rxd');
  await t.key('Backspace');
  expect(doc.length).toBe(content.length);
  expect(doc.text.slice(19,22)).toBe('rdi');
 }
 expect(doc.text===content).toBeTruthy();
 for(let i=0;i<40;i++){
  await t.key('z',{ctrl:true});
  expect(doc.length).toBe(content.length+(i%2?0:1));
  expect(doc.text.slice(19,22)).toBe(i%2?'rdi':'rxd');
 }
 expect(doc.text===content).toBeTruthy();
 await t.settle();expect(doc.blocks()[0].runs[0].text.startsWith('Paragraph 000000: ord')).toBeTruthy();
 expect(doc.blocks().length).toBe(200);expect((await t.frame(12)).idleJsTicks).toBe(0);
});
