import {test,expect} from 'inlay:test';
import {createDocument,RichEditor} from 'inlay:rich';
const outline=createDocument('outline','父项\n子项\n孙项');
outline.block(0,outline.length,'bullet');
export function render(){return <Col cls="w-full h-full bg-surface p-4 gap-3">
 <RichEditor id="outline" document={outline} height={260}/>
</Col>}
test('indent commands nest list paragraphs and keep undo and preview layout',async t=>{
 await t.settle();await t.click({id:'outline'});
 await t.key('Home',{ctrl:true});await t.key('ArrowDown');await t.key('End',{shift:true});
 await t.click({id:'outline-more'});await t.settle();
 await t.click({id:'outline-indent'});await t.settle();
 expect(outline.blocks()[1].indent).toBe(1);
 expect(outline.blocks()[2].indent===undefined).toBeTruthy();
 await t.click({id:'outline-outdent'});await t.settle();expect(outline.blocks()[1].indent===undefined).toBeTruthy();
 await t.key(']',{ctrl:true});await t.settle();expect(outline.blocks()[1].indent).toBe(1);
 await t.key('Home',{ctrl:true});await t.key('ArrowDown');await t.key('ArrowDown');await t.key('End',{shift:true});
 await t.key(']',{ctrl:true});await t.key(']',{ctrl:true});await t.settle();
 expect(outline.blocks().map(b=>b.indent||0)).toEqual([0,1,2]);
 await t.key('[',{ctrl:true});await t.settle();expect(outline.blocks()[2].indent).toBe(1);
 await t.click({id:'outline-indent'});await t.settle();expect(outline.blocks()[2].indent).toBe(2);
 await t.click({id:'outline-preview'});await t.settle();
 const nodes=(await t.queryAll({role:'StaticText'})).map(n=>({label:n.label,x:n.bounds.x}));
 const father=nodes.find(n=>n.label.includes('父项')),child=nodes.find(n=>n.label.includes('子项')),grand=nodes.find(n=>n.label.includes('孙项'));
 if(!father||!child||!grand)throw Error('missing nested preview text');
 expect(child.x).toBeGreaterThan(father.x);
 expect(grand.x).toBeGreaterThan(child.x);
 await t.click({id:'outline-edit'});await t.settle();
 await t.click({id:'outline-undo'});await t.settle();expect(outline.blocks()[2].indent).toBe(1);
 await t.click({id:'outline-redo'});await t.settle();expect(outline.blocks()[2].indent).toBe(2);
 await t.click({id:'outline'});await t.key('Home',{ctrl:true});await t.key('ArrowDown');await t.key('End');await t.key('Enter');await t.type(null,'新同级');await t.settle();
 const extended=outline.blocks();
 expect(extended.length).toBe(4);expect(extended[2].type).toBe('bullet');expect(extended[2].indent).toBe(1);
 expect(extended[2].runs[0].text).toBe('新同级');expect(extended[3].indent).toBe(2);
 expect((await t.frame(12)).idleJsTicks).toBe(0);
});
