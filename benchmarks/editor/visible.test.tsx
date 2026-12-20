import {test,expect} from 'inlay:test';
import {openDocument,RichEditor} from 'inlay:rich';

// The first insert uses the seed. Each later scalar has its own writer clock.
const text='a'+'x'.repeat(10000);
const edits='["w",2,["seed:1:0","x"]'+',"x"'.repeat(9999)+']';
const archive='{"schema":6,"blocks":[],"groups":[["seed",1,["root","a"]],'+edits+']}';
const doc=openDocument('w',archive);
export function render(){
    return <Col cls="w-full h-full bg-surface"><RichEditor id="editor" document={doc} height={400}/></Col>;
}
test('edit and undo in a wrapped paragraph with 10000 visible insertions',async t=>{
    await t.settle();expect(doc.text===text).toBeTruthy();
    expect(doc.cursor(5000).head).toBe('w:5000:0');
    await t.click({id:'editor'});await t.key('End',{ctrl:true});
    for(let i=0;i<4;i++){
        await t.type(null,'t');expect(doc.text===text+'t').toBeTruthy();
        await t.key('z',{ctrl:true});expect(doc.text===text).toBeTruthy();
    }
    expect((await t.frame(12)).idleJsTicks).toBe(0);
});
