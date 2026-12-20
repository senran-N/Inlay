import {test,expect} from 'inlay:test';
import {openDocument,RichEditor} from 'inlay:rich';

// Formatting comes last, so loading must resolve the effects of older edits.
const pair=',["seed:1:0","x"],["seed:1:0"]';
const format={actor:'w',clock:10002,kind:'format',ranges:[['seed:1:0',1]],format:{bold:true}};
const archive='{"schema":6,"blocks":[],"groups":[["seed",1,["root","a"]],["w",2'+pair.repeat(5000)+','+JSON.stringify(format)+']]}';
const start=Date.now();
const doc=openDocument('w',archive);
const elapsed=Date.now()-start;
export function render(){
    return <Col cls="w-full h-full bg-surface"><RichEditor id="editor" document={doc} height={400}/></Col>;
}
test('restore formatting and peer cursors on erased characters',async t=>{
    await t.metric('restore_ms',elapsed);await t.settle();
    expect(doc.marksAt(0).bold).toBeTruthy();
    expect(doc.serialize()===archive).toBeTruthy();await t.settle();
    doc.presence({actor:'guest',anchor:'w:2:0',head:'w:10000:0'});
    await t.settle();
    const [peer]=doc.cursors();
    expect(peer.anchor).toBe(1);expect(peer.head).toBe(1);
    doc.leave('guest');await t.settle();
    doc.undo();expect(!!doc.marksAt(0).bold).toBe(false);await t.settle();
    doc.undo();expect(doc.text).toBe('ax');await t.settle();
    doc.redo();expect(doc.text).toBe('a');await t.settle();
    await t.click({id:'editor'});await t.key('End',{ctrl:true});
    await t.type(null,'t');expect(doc.text).toBe('at');
    await t.key('z',{ctrl:true});expect(doc.text).toBe('a');
    expect((await t.frame(12)).idleJsTicks).toBe(0);
});
