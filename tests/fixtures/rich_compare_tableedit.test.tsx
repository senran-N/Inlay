import {test,expect} from 'inlay:test';
import {fromMarkdown,RichEditor} from 'inlay:rich';
const rows=Array.from({length:40},(_,i)=>`| R${i} | ${i} | alpha | beta |`).join('\n');
const doc=fromMarkdown('bench','| Key | Value | Left | Right |\n| --- | --- | --- | --- |\n'+rows+'\n');
export function render(){
 const [count,setCount]=useState(41);
 return <Col cls="w-full h-full bg-surface">
  <Button id="edit" onClick={()=>{doc.insertAxis(0,'row',1);setCount(doc.marksAt(0).table!.length);}}>Insert row</Button>
  <Text id="rows">{'rows:'+count}</Text>
  <RichEditor id="perf-editor" document={doc} height={580}/>
 </Col>;
}
test('insert forty table rows',async t=>{
 await t.settle();
 for(let i=0;i<40;i++){
  await t.click({id:'edit'});
  expect((await t.get({id:'rows'})).label).toBe('rows:'+(42+i));
 }
 expect((await t.frame(12)).idleJsTicks).toBe(0);
});
