import {test,expect} from 'inlay:test';
import {openDocument,RichEditor} from 'inlay:rich';

// Supply a saved log without holding the source document on the script heap.
const pair=',["seed:1:0","x"],["seed:1:0"]';
const json='{"schema":6,"blocks":[],"groups":[["seed",1,["root","a"]],["w",2'+pair.repeat(5000)+']]}';
const start=Date.now();
const doc=openDocument('w',json);
const elapsed=Date.now()-start;
export function render(){
    return <Col cls="w-full h-full bg-surface"><RichEditor id="editor" document={doc} height={400}/></Col>;
}
test('restore 10000 edits, undo, redo, reopen as a peer and continue typing',async t=>{
    await t.metric('restore_ms',elapsed);
    await t.settle();expect(doc.text).toBe('a');expect(doc.canUndo).toBeTruthy();
    expect(doc.serialize()===json).toBeTruthy();await t.settle();
    doc.undo();expect(doc.text).toBe('ax');await t.settle();
    doc.redo();expect(doc.text).toBe('a');await t.settle();
    const saved=doc.serialize();await t.settle();
    const peer=openDocument('peer',saved);
    expect(peer.text).toBe('a');expect(peer.canUndo).toBe(false);await t.settle();
    await t.click({id:'editor'});await t.key('End',{ctrl:true});
    await t.type(null,'t');expect(doc.text).toBe('at');
    await t.key('z',{ctrl:true});expect(doc.text).toBe('a');
    expect((await t.frame(12)).idleJsTicks).toBe(0);
});
