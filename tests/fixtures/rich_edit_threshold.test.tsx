import {test,expect} from 'inlay:test';
import {createDocument,RichEditor} from 'inlay:rich';
const body='one short paragraph\n'.repeat(1639).slice(0,32768);
const first=createDocument('a',body),second=createDocument('b',body+'X');
export function render(){
 const [other,switchDoc]=useState(false);
 return <Col cls="w-full h-full bg-surface">
  <Button id="next" onClick={()=>switchDoc(true)}>Next</Button>
  <RichEditor id="editor" document={other?second:first} height={480}/>
 </Col>;
}
test('editing stays active across the preview threshold and resets on document switch',async t=>{
 await t.settle();await t.click({id:'editor'});await t.key('End',{ctrl:true});
 await t.type(null,'X');await t.settle();
 expect((await t.find({id:'editor-undo'})).found).toBeTruthy();
 await t.type(null,'Y');await t.settle();expect(first.text.endsWith('XY')).toBeTruthy();
 await t.click({id:'next'});await t.settle();
 expect((await t.find({id:'editor-undo'})).found).toBeFalsy();
});
