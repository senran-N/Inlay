import {test,expect} from 'inlay:test';
import {createDocument,RichEditor} from 'inlay:rich';
const body='Unit 42 · Quick notes on the little foxtrot. 追寻踪迹，海风与潮汐。😀\n'.repeat(600);
const doc=createDocument('writer',body);
doc.block(0,1,'heading');doc.format(1,7,{underline:true,color:'#396aa0'});
export function render(){return <Col cls="w-full h-full bg-surface p-4"><RichEditor id="page" document={doc} height={456}/></Col>}
test('long mixed text: end, edit, undo and idle',async t=>{
 await t.settle();await t.click({id:'page'});await t.key('End',{ctrl:true});await t.type(null,'TAIL');await t.settle();
 expect(doc.text.slice(-4)).toBe('TAIL');await t.key('z',{ctrl:true});await t.settle();expect(doc.text===body).toBeTruthy();
 await t.key('a',{ctrl:true});await t.key('b',{ctrl:true});await t.settle();
 expect(doc.marksAt(30000).bold).toBeTruthy();expect(doc.marksAt(1).underline).toBeTruthy();
 await t.key('Backspace');await t.settle();expect(doc.text).toBe('');
 await t.key('z',{ctrl:true});await t.settle();expect(doc.text===body).toBeTruthy();
 expect(doc.marksAt(30000).bold).toBeTruthy();
 await t.key('z',{ctrl:true});await t.settle();expect(doc.marksAt(30000).bold).toBeFalsy();
 await t.key('Home',{ctrl:true});await t.settle();
 expect((await t.frame(12)).idleJsTicks).toBe(0);
});

test('immutable offset tables across ASCII, BMP, astral text and paragraph boundaries',async()=>{
 for(const unit of ['ASCII\n','海岸\n','x🌊é\n','אבג·المدّ\n']){
  const text=unit.repeat(180),d=createDocument('test',text);
  d.replace(0,0,'新🌊');d.replace(5,7,'XYZ');d.format(11,26,{bold:true});
  let bytes=0,units=0,i=0;
  for(const ch of d.text){
   const c=ch.codePointAt(0)??0;
   if(d.byteAt(i)!==bytes||d.unitAt(i)!==units||d.indexAt(bytes)!==i||d.indexFromUnit(units)!==i)throw Error('index mismatch at '+i);
   units+=ch.length;bytes+=c<128?1:c<2048?2:c<65536?3:4;++i;
  }
  expect(d.byteAt(i)).toBe(bytes);expect(d.length).toBe(i);expect(d.paragraph(i).index).toBe(d.text.split('\n').length-1);
 }
});
