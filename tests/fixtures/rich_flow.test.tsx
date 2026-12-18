import {test,expect} from 'inlay:test';
import {createDocument,RichEditor,fromHTML,fromMarkdown,openDocument} from 'inlay:rich';
const d=fromHTML('lin','<h1>Field Notes · 海岸</h1><p>这里有 <strong>粗体</strong> 和 <em>italic</em>，<u>下划线</u> 与 <s>删除线</s>。</p><ol><li>First item</li><li>Second item</li></ol><blockquote>海风，浪花和夕阳。</blockquote><p><code>const tide = 2</code> · <a href="https://example.org">参考资料</a></p>');
const remote=openDocument('su',d.serialize());
d.presence(remote.cursor(24,28));
const blank=createDocument('test','');
export function render(){
 return <Col cls="w-full h-full p-4 gap-3 bg-surface">
  <RichEditor id="body" label="文稿" document={d} height={292}/>
  <RichEditor id="target" label="摘录" document={blank} height={211}/>
 </Col>;
}
test('native rich copy, cut and paste preserve blocks and marks, undo, then paste plain',async t=>{
 await t.settle();await t.click({id:'body'});await t.key('a',{ctrl:true});await t.key('c',{ctrl:true});await t.settle();
 expect(clipboardReadHTML()).toBe(d.html());expect(clipboardRead()).toBe(d.text);
 await t.click({id:'target'});await t.key('v',{ctrl:true});await t.settle();expect(blank.html()).toBe(d.html());
 await t.key('a',{ctrl:true});await t.key('x',{ctrl:true});await t.settle();expect(blank.text).toBe('');
 await t.key('z',{ctrl:true});await t.settle();expect(blank.html()).toBe(d.html());
 await t.key('a',{ctrl:true});await t.key('v',{ctrl:true,shift:true});await t.settle();
 expect(blank.text).toBe(d.text);expect(blank.html().includes('<strong>')).toBeFalsy();
 await t.key('a',{ctrl:true});await t.key('Backspace');await t.settle();
});
test('typing marks, Unicode input, search, replacement, list continuation and undo',async t=>{
 await t.click({id:'target'});await t.key('a',{ctrl:true});await t.type(null,'海鸥🌊');await t.settle();
 await t.key('b',{ctrl:true});await t.type(null,' blue');await t.settle();expect(blank.html()).toContain('<strong> blue</strong>');
 await t.key('f',{ctrl:true});await t.settle();await t.type({id:'target-attribute'},'blue');await t.settle();
 expect((await t.get({id:'target-matches'})).label).toBe('0 / 1');
 await t.click({id:'target-next'});await t.settle();await t.type({id:'target-replacement'},'ocean');await t.click({id:'target-replace'});await t.settle();
 expect(blank.text).toBe('海鸥🌊 ocean');expect(blank.html()).toContain('<strong> ocean</strong>');
 await t.click({id:'target-cancel'});await t.click({id:'target-bullet'});await t.settle();
 await t.key('End',{ctrl:true});await t.key('Enter');await t.type(null,'New list');await t.settle();
 expect(blank.blocks()[1].type).toBe('bullet');
 await t.key('Enter');await t.settle();await t.key('Enter');await t.settle();
 expect(blank.blocks().length).toBe(3);expect(blank.blocks()[2].type).toBe('paragraph');
 await t.type(null,'End.');await t.settle();expect(blank.text).toContain('New list\nEnd.');
 expect((await t.frame(20)).idleJsTicks).toBe(0);
});
test('reject unsupported clipboard markup, handle lookalike characters, emoji scalar selection and import',async()=>{
 const a=createDocument('b','a🌲b');expect(a.byteAt(2)).toBe(5);expect(a.indexAt(5)).toBe(2);expect(a.unitAt(2)).toBe(3);
 const x=fromMarkdown('b','# 标题\n- [ ] one\n- [x] two\n1. 三\n2. 四');
 expect(fromHTML('aa',x.html()).blocks()).toEqual(x.blocks());expect(fromMarkdown('aa',x.markdown()).blocks()).toEqual(x.blocks());
 let bad=0;for(const html of ['<img src="../image.png">','<a href="javascript:foo">X</a>','<span onclick="x">X</span>','<script>bad</script>']){
  try{a.pasteHTML(0,3,html);}catch{bad++;}
 }
 expect(bad).toBe(4);expect(a.text).toBe('a🌲b');
});test('equal scalars, pointer selection, links, object edit and history',async t=>{
 await t.click({id:'target'});await t.key('a',{ctrl:true});await t.type(null,'aaaa');await t.settle();
 blank.block(0,0,'paragraph');blank.clear(0,4);blank.format(1,2,{italic:true});blank.format(2,3,{bold:true});await t.settle();
 await t.key('Home',{ctrl:true});await t.key('Right');await t.key('Right');await t.key('Delete');await t.settle();
 expect(blank.html()).toBe('<p>a<em>a</em>a</p>');
 await t.key('z',{ctrl:true});await t.key('Backspace');await t.settle();
 expect(blank.html()).toBe('<p>a<strong>a</strong>a</p>');
 await t.drag({id:'target'},[.01,.1],[.6,.1],7);await t.settle();
 expect((await t.get({id:'target-count'})).label).toContain('选中 3');
 await t.click({id:'target-link'});await t.settle();await t.type({id:'target-attribute'},'https://example.org');
 await t.click({id:'target-apply'});await t.settle();expect(blank.marksAt(1).link).toBe('https://example.org');
 await t.key('End',{ctrl:true});await t.click({id:'target-more'});await t.click({id:'target-table'});await t.settle();
 await t.click({id:'target-apply'});await t.settle();expect(blank.marksAt(3).table?.[1][0]).toBe('项目');
 expect((await t.get({id:'target-object'})).label).toContain('2 行');
 await t.click({id:'target-editObject'});await t.settle();await t.click({id:'target-apply'});await t.settle();
 expect(blank.length).toBe(4);await t.key('Backspace');await t.settle();expect(blank.text).toBe('aaa');
 await t.key('z',{ctrl:true});await t.settle();expect(blank.marksAt(3).table?.[0][1]).toBe('数值');
 await t.click({id:'target-preview'});await t.settle();await t.click({id:'target-edit'});await t.settle();
 expect((await t.frame(12)).idleJsTicks).toBe(0);
});test('clipboard fallback, search across blocks, typed links and remote caret stability',async t=>{
 await t.click({id:'target'});await t.key('a',{ctrl:true});await t.settle();
 clipboardWriteRich('Ocean 🌊','<p><script>x</script></p>');await t.key('v',{ctrl:true});await t.settle();
 expect(blank.text).toBe('Ocean 🌊');expect((await t.get({id:'target-error'})).label).toContain('纯文本');
 await t.key('a',{ctrl:true});clipboardWriteRich('still here','<p></p>');await t.key('v',{ctrl:true});await t.settle();
 expect(blank.text).toBe('still here');
 await t.key('a',{ctrl:true});await t.key('k',{ctrl:true});await t.settle();
 await t.key('a',{ctrl:true});await t.type(null,'https://example.com/notes');await t.click({id:'target-apply'});await t.settle();
 expect(blank.marksAt(3).link).toBe('https://example.com/notes');
 await t.key('Home');await t.key('Right');await t.click({id:'target-link'});await t.settle();
 await t.click({id:'target-remove'});await t.settle();expect(blank.html().includes('<a ')).toBeFalsy();
 await t.key('End',{ctrl:true});await t.key('Enter');await t.type(null,'new');await t.settle();
 expect(blank.search('HERE\nnEw')).toEqual([{from:6,to:14}]);
 const peer=openDocument('peer',blank.serialize());const pos=peer.cursor(0,4);
 peer.replace(0,0,'📝');blank.receive(peer.operations());blank.presence(pos);await t.settle();
 expect(blank.cursors()[0].head).toBe(5);await t.type(null,'!');await t.settle();
 expect(blank.text).toBe('📝still here\nnew!');blank.leave('peer');
 await t.key('z',{ctrl:true});await t.settle();expect(blank.text).toBe('📝still here\nnew');
 await t.key('a',{ctrl:true});await t.key('Delete');await t.settle();
 clipboardWriteRich('清单\n出发\n抵达','<h2>清单</h2><ul><li data-checked="true">出发</li><li data-checked="false">抵达</li></ul>');
 await t.key('v',{ctrl:true});await t.settle();expect(blank.blocks()[2].type).toBe('task');
 await t.key('Home',{ctrl:true});await t.settle();expect((await t.frame(12)).idleJsTicks).toBe(0);
});test('task marker and composing in a formatted heading',async t=>{
 await t.drag({id:'target'},[.035,.44],[.035,.44],2);await t.settle();
 expect(blank.blocks()[2].type).toBe('done');await t.key('z',{ctrl:true});await t.settle();
 expect(blank.blocks()[2].type).toBe('task');
 await t.key('Home',{ctrl:true});await t.key('Right');await t.preedit('拼音',1,1);await t.settle();
 expect(blank.text).toBe('清单\n出发\n抵达');await t.preedit('');await t.type(null,'点');await t.settle();
 expect(blank.text).toBe('清点单\n出发\n抵达');await t.key('z',{ctrl:true});await t.settle();
 expect(blank.text).toBe('清单\n出发\n抵达');expect((await t.frame(12)).idleJsTicks).toBe(0);
});