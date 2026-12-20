import {test,expect} from 'inlay:test';
import {fromMarkdown,RichEditor} from 'inlay:rich';
const rows=Array.from({length:40},(_,i)=>`| R${i} | ${i} | alpha | beta |`).join('\n');
const doc=fromMarkdown('bench','| Key | Value | Left | Right |\n| --- | --- | --- | --- |\n'+rows+'\n');
export function render(){
 const [first,setFirst]=useState('Key');
 return <Col cls="w-full h-full bg-surface">
  <Button id="edit" onClick={()=>{
   doc.editCells(0,[{row:0,column:0,value:first==='Key'?'xKey':'Key'}]);
   setFirst(doc.marksAt(0).table![0][0]);
  }}>Edit cell</Button>
  <Text id="first">{'cell:'+first}</Text>
  <RichEditor id="perf-editor" document={doc} height={580}/>
 </Col>;
}
test('toggle the first header cell forty times',async t=>{
 await t.settle();
 for(let i=0;i<40;i++){
  await t.click({id:'edit'});
  expect((await t.get({id:'first'})).label).toBe(i%2?'cell:Key':'cell:xKey');
 }
 expect((await t.frame(12)).idleJsTicks).toBe(0);
});
