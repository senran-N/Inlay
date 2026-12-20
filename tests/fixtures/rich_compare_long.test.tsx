import {test,expect} from 'inlay:test';
import {createDocument,RichEditor} from 'inlay:rich';
const content=Array.from({length:1500},(_,i)=>(`Paragraph ${String(i).padStart(6,'0')}: `+'ordinary text '.repeat(6)).slice(0,80)).join('\n');
const doc=createDocument('bench',content);
export function render(){return <Col cls="w-full h-full bg-surface"><RichEditor id="perf-editor" document={doc} height={620}/></Col>}
test('render long document',async t=>{await t.settle();expect(doc.blocks().length).toBe(1500);expect((await t.frame(12)).idleJsTicks).toBe(0);});
