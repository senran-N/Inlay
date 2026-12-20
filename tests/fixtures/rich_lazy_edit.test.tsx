import {test,expect} from 'inlay:test';
import {createDocument,RichEditor} from 'inlay:rich';
const body='Long line of text for lazy activation.\n'.repeat(1200);
const doc=createDocument('writer',body);
export function render(){return <Col cls="w-full h-full bg-surface p-4"><RichEditor id="lazy" document={doc} height={456}/></Col>}
test('long editor starts as virtualized preview and arms native input on click',async t=>{
 await t.settle();
 expect(body.length).toBeGreaterThan(32768);
 expect((await t.find({id:'lazy-undo'})).found).toBeFalsy();
 await t.click({id:'lazy'});await t.settle();
 expect((await t.find({id:'lazy-undo'})).found).toBeTruthy();
 await t.key('End',{ctrl:true});await t.type(null,'TAIL');await t.settle();
 expect(doc.text.endsWith('TAIL')).toBeTruthy();
 expect((await t.frame(12)).idleJsTicks).toBe(0);
});
