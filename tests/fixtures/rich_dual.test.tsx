import {test,expect} from 'inlay:test';
import {createDocument,RichEditor} from 'inlay:rich';
const a=createDocument('a','alpha\n一'),b=createDocument('b','bravo\n二');
a.format(0,5,{bold:true});b.format(0,5,{italic:true});
export function render(){return <Row cls="w-full h-full bg-surface">
 <Col cls="flex-1 min-w-0"><RichEditor id="one" document={a} height={300}/></Col>
 <Col cls="flex-1 min-w-0"><RichEditor id="two" document={b} height={300}/></Col>
</Row>}
test('focus and undo stay local to each editor',async t=>{
 await t.settle();
 const cases:[string,typeof a,string,string][]=[['one',a,'alpha\n一','Q'],['two',b,'bravo\n二','P']];
 for(let batch=0;batch<4;batch++){
  for(const [id,doc,origin,insert] of cases){
   await t.click({id});await t.key('End',{ctrl:true});
   await t.preedit('拼音',2,0);expect(doc.text).toBe(origin);await t.preedit('');
   await t.type(null,insert);await t.settle();expect(doc.text).toBe(origin+insert);
   await t.key('z',{ctrl:true});await t.settle();expect(doc.text).toBe(origin);
  }
  expect(a.marksAt(1).bold).toBeTruthy();expect(b.marksAt(1).italic).toBeTruthy();
  expect((await t.frame(12)).idleJsTicks).toBe(0);
 }
});
