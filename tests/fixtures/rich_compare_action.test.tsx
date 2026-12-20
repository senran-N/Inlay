import {test,expect} from 'inlay:test';
import {createDocument,RichEditor} from 'inlay:rich';
const doc=createDocument('bench','Hello world');
let inserted=false;
export function render(){const [current,setCurrent]=useState(doc.text);return <Col cls="w-full h-full p-4 gap-2 bg-surface">
 <Button id="edit" onClick={()=>{if(!inserted)doc.replace(0,0,'x');else doc.replace(0,1,'');inserted=!inserted;setCurrent(doc.text);}}>Edit</Button>
 <Text id="value">{'value:'+current}</Text>
 <RichEditor id="perf-editor" document={doc} height={260}/>
</Col>}
test('fifty UI button interactions',async t=>{
 await t.settle();
 const times=[];
 for(let i=0;i<50;i++){
  const t0=Date.now();
  await t.click({id:'edit'});
  times.push(Date.now()-t0);
  expect((await t.get({id:'value'})).label).toBe(i%2?'value:Hello world':'value:xHello world');
 }
 await t.metric('LAT_JSON',JSON.stringify(times));
 expect(doc.text).toBe('Hello world');
 expect((await t.frame(12)).idleJsTicks).toBe(0);
});
