import {test,expect} from 'inlay:test';
import {RichEditor,createDocument,openDocument,connectDocument,fromHTML,fromMarkdown} from 'inlay:rich';
const draft=createDocument('owner','Hello 北京');
export function render(){return <Col cls="w-full h-full p-4 gap-3 bg-surface">
 <RichEditor document={draft} id="pad"/>
 <Text id="summary">{draft.html()}</Text>
</Col>}
test('structured formatting, block split, embeds, round trip, history',async()=>{
 const a=createDocument('a','A🌲B\nsecond');
 a.format(1,6,{bold:true,color:'#467ab0'});a.block(0,2,'heading');a.block(4,a.length,'quote');
 expect(a.blocks()[1].type).toBe('quote');expect(a.blocks()[1].runs[0].marks.bold).toBeTruthy();
 a.replace(3,4,'');expect(a.blocks().length).toBe(1);a.undo();expect(a.blocks().length).toBe(2);
 a.insertObject(a.length,'table',[['A','B'],['1','2']]);a.insertObject(a.length,'embed','chart');a.insertObject(a.length,'image','photo.png');
 a.format(0,1,{link:'https://example.org/a?b=1&c=2',italic:true,underline:true,strikethrough:true});
 expect(fromHTML('b',a.html()).blocks()).toEqual(a.blocks());
 expect(openDocument('c',a.serialize()).blocks()).toEqual(a.blocks());

 const clip=a.copy(0,6),other=createDocument('paste','x');
 other.replaceRuns(1,1,clip.runs);expect(other.text).toBe('x'+clip.text);expect(other.marksAt(1).italic).toBeTruthy();
 other.undo();expect(other.text).toBe('x');other.pasteHTML(0,1,clip.html);expect(other.html()).toBe(clip.html);
 const stable=other.serialize();let collision=false;
 try{other.receive([{actor:'broken',clock:3,kind:'replace',after:'root',ranges:[],runs:[{text:'!',marks:{}}]},
  {actor:'paste',clock:2,kind:'replace',after:'root',ranges:[],runs:[{text:'bad',marks:{}}]}]);}catch{collision=true;}
 expect(collision).toBeTruthy();expect(other.serialize()).toBe(stable);
 const md='## Heading\n- **Bold** and _italic_\n> [link](https://example.org)';
 expect(fromMarkdown('m',md).markdown()).toBe(md);
 let rejected=false;try{fromHTML('z','<p><script>bad</script></p>')}catch{rejected=true}expect(rejected).toBeTruthy();
});
test('offline edits, reversed deliveries, duplicates, presence, selective undo',async()=>{
 const a=createDocument('one','ABC'),b=createDocument('two','ABC'),c=createDocument('three','ABC');
 a.replace(1,1,'你好');b.replace(1,1,'xyz');c.replace(1,2,'');
 a.format(0,1,{bold:true});b.format(0,1,{italic:true});c.format(0,1,{bold:false});
 const ops=[...a.operations(),...b.operations(),...c.operations()];
 a.receive(ops);b.receive(ops.reverse());for(const op of ops)c.receive([op,op]);
 expect(a.serialize()).toBe(c.serialize());expect(a.html()).toBe(b.html());expect(a.html()).toBe(c.html());
 a.undo();a.undo();b.receive(a.operations());expect(a.text).toBe('AxyzC');expect(a.text).toBe(b.text);
 const t1=connectDocument(a,p=>t2.receive(p));const t2=connectDocument(b,p=>t1.receive(p));
 a.redo();t2.sync();expect(a.text).toBe(b.text);t2.cursor(2,3);expect(a.cursors()[0].head).toBe(3);
 a.replace(0,0,'!');expect(a.cursors()[0].head).toBe(4);t2.close();expect(a.cursors().length).toBe(0);t1.close();
});
test('native selection and formatting controls',async t=>{
 await t.click({id:'pad'});await t.key('a',{ctrl:true});await t.settle();
 await t.click({id:'pad-bold'});await t.settle();expect(draft.html()).toContain('<strong>');
 await t.click({id:'pad-undo'});await t.settle();expect(draft.html()).toBe('<p>Hello 北京</p>');
 await t.click({id:'pad-redo'});await t.settle();expect(draft.html()).toContain('<strong>');
 await t.click({id:'pad'});await t.key('End');await t.type(null,'!');await t.settle();expect(draft.text).toContain('!');

 await t.key('z',{ctrl:true});await t.settle();expect(draft.text).toBe('Hello 北京');
 await t.key('y',{ctrl:true});await t.settle();expect(draft.text).toContain('!');
 await t.key('a',{ctrl:true});await t.settle();await t.click({id:'pad-link'});await t.settle();
 await t.type({id:'pad-attribute'},'https://example.org');await t.click({id:'pad-apply'});await t.settle();
 expect(draft.html()).toContain('href="https://example.org"');
 expect((await t.frame(12)).idleJsTicks).toBe(0);
});