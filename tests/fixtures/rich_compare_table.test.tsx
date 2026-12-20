import {test,expect} from 'inlay:test';
import {fromMarkdown,RichEditor} from 'inlay:rich';
const rows=Array.from({length:120},(_,i)=>`| R${i} | ${i} | alpha | beta |`).join('\n');
const doc=fromMarkdown('bench','| Key | Value | Left | Right |\n| --- | --- | --- | --- |\n'+rows+'\n');
export function render(){return <Col cls="w-full h-full bg-surface"><RichEditor id="perf-editor" document={doc} height={620}/></Col>}
test('render one hundred twenty row table',async t=>{await t.settle();expect(doc.marksAt(0).table?.length).toBe(121);expect((await t.frame(12)).idleJsTicks).toBe(0);});
