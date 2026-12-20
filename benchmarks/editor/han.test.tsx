import {test,expect} from 'inlay:test';
import {createDocument,RichEditor} from 'inlay:rich';

const paragraph='清晨，河水从石桥下流过。岸边的柳树随风摇动，远处传来几声鸟鸣。';
const text=paragraph.repeat(96);
const doc=createDocument('han',text);
export function render(){
    return <Col cls="w-full h-full bg-surface"><RichEditor id="editor" document={doc} height={400}/></Col>;
}
test('wrap Han text with punctuation and undo a trailing edit',async t=>{
    await t.settle();expect(doc.text===text).toBeTruthy();
    await t.click({id:'editor'});await t.key('End',{ctrl:true});
    await t.type(null,'t');expect(doc.text===text+'t').toBeTruthy();
    await t.key('z',{ctrl:true});expect(doc.text===text).toBeTruthy();
    expect((await t.frame(12)).idleJsTicks).toBe(0);
});
