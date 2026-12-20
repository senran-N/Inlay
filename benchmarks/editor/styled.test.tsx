import {test,expect} from 'inlay:test';
import {createDocument,RichEditor} from 'inlay:rich';

const text='a'+'x'.repeat(10000);
const doc=createDocument('w',text);
doc.format(5000,5001,{bold:true});
export function render(){
    return <Col cls="w-full h-full bg-surface"><RichEditor id="editor" document={doc} height={400}/></Col>;
}
test('edit a wrapped paragraph with a single bold character',async t=>{
    await t.settle();expect(doc.marksAt(5000).bold).toBeTruthy();
    await t.click({id:'editor'});await t.key('End',{ctrl:true});
    await t.type(null,'t');expect(doc.text===text+'t').toBeTruthy();
    await t.key('z',{ctrl:true});expect(doc.text===text).toBeTruthy();
    expect(doc.marksAt(5000).bold).toBeTruthy();
    expect((await t.frame(12)).idleJsTicks).toBe(0);
});
