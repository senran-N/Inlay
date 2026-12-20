import {test} from 'node:test';
import assert from 'node:assert/strict';
import {createDocument,openDocument,createTreeDocument,createSchema,fromHTML,fromMarkdown,RichBlocks,RichView} from '../src/modules/rich.mjs';

const rules={section:['paragraph'],paragraph:[]};
const schema=createSchema({blocks:['section'],tree:{document:['section','paragraph'],...rules}});
const initial=[{type:'section',children:[{type:'paragraph',text:'P'}]}];

test('check child types against their own parent during initialization and paste',()=>{
    const restricted=createSchema({blocks:['section'],tree:{document:['section'],...rules}});
    const d=createTreeDocument('a',restricted,initial);
    assert.equal(d.tree()[0].children[0].text,'P');
    const before=d.serialize();
    assert.throws(()=>d.paste({type:'section',children:[{type:'section'}]},'root',1),RangeError);
    assert.equal(d.serialize(),before);
});

test('concurrent removal of a parent and descendant converges',()=>{
    const a=createTreeDocument('a',schema,initial),z=createTreeDocument('z',schema,initial);
    const parent=a.remove('seed:1'),child=z.remove('seed:2');
    a.receive([child]);z.receive([parent]);
    assert.deepEqual(a.tree(),[]);assert.equal(a.serialize(),z.serialize());
    a.undo();assert.deepEqual(a.tree()[0].children,[]);
});

test('a block change cannot invalidate an earlier tree move',()=>{
    const d=createDocument('a','S\nP',schema);
    d.block(0,1,'section');
    const [s,p]=d.nodeTree();d.moveNode(p.id,s.id,0);
    const before=d.serialize();
    assert.throws(()=>d.block(0,1,'paragraph'),RangeError);
    assert.equal(d.serialize(),before);
    assert.deepEqual(openDocument('b',before).nodeTree(),d.nodeTree());
});

function sample(){
    const d=createDocument('seedTable');d.insertObject(0,'table',[['A','B','C']]);return d.serialize();
}
test('axis edits cannot hide an unrelated cell',()=>{
    const d=openDocument('a',sample());d.mergeCells(0,0,0,0,1);
    const before=d.serialize();
    assert.throws(()=>d.deleteAxis(0,'column',1),RangeError);
    assert.throws(()=>d.insertAxis(0,'column',1),RangeError);
    assert.throws(()=>d.editCells(0,[{row:0,column:1,value:'lost'}]),RangeError);
    assert.equal(d.serialize(),before);assert.match(d.html(),/>C</);
    d.editCells(0,[{row:0,column:0,value:'new'}]);assert.match(d.html(),/colspan="2">new/);
});
for(const actor of ['a','z'])test('concurrent merge preserves a conflicting edit by '+actor,()=>{
    const a=openDocument('m',sample()),b=openDocument(actor,sample());
    const merge=a.mergeCells(0,0,0,0,1),edit=b.editCells(0,[{row:0,column:1,value:'NEW'}]);
    a.receive([edit]);b.receive([merge]);
    assert.equal(a.serialize(),b.serialize());assert.equal(a.html(),b.html());
    assert.match(a.html(),/>NEW</);assert.match(a.html(),/>C</);
    assert.equal(openDocument('c',a.serialize()).html(),a.html());
});
test('literal paragraph prefixes survive Markdown export',()=>{
    const doc=createDocument('writer','1. apples\n  2. pears\n    code-shaped text\n  + note');
    assert.deepEqual(fromMarkdown('reader',doc.markdown()).blocks(),doc.blocks());
    const list=fromMarkdown('writer','1. apples\n  2. pears');
    assert.deepEqual(fromMarkdown('reader',list.markdown()).blocks(),list.blocks());
});

test('literal table marker text survives HTML and Markdown export',()=>{
    const d=createDocument('a');d.insertObject(0,'table',[['\uE000','\uE0011x2\uE002text']]);
    assert.match(d.markdown(),/\uE000/);assert.match(d.html(),/\uE0011x2\uE002text/);
    assert.equal(fromHTML('b',d.html()).html(),d.html());
    assert.throws(()=>fromHTML('b','<table><tr><td rowspan="2">x</td></tr></table>'),RangeError);
});
test('custom block appends preserve marks and embedded objects',()=>{
    const d=createDocument('a','😀y',schema);d.block(0,1,'section');d.format(0,1,{bold:true});
    d.insertObject(2,'table',[['A']]);
    globalThis.useState=()=>[0,()=>{}];globalThis.useEffect=()=>{};globalThis.useRef=current=>({current});
    globalThis.ui=new Proxy({},{get:()=>()=>null});
    let view;
    RichBlocks({document:d,nodeViews:{section:p=>{view=p;}}});
    view.update(view.text+'Z');
    assert.equal(d.marksAt(0).bold,true);assert.equal(d.marksAt(1).bold,undefined);
    assert.deepEqual(d.marksAt(2).table,[['A']]);assert.equal(d.text,'😀y\ufffcZ');
    d.undo();assert.equal(d.text,view.text);
});

test('concurrent parent type and indentation changes keep both logs replayable',()=>{
    const seed=createDocument('base','S\nP',schema);seed.block(0,1,'section');
    const a=openDocument('a',seed.serialize()),b=openDocument('b',seed.serialize());
    const type=a.block(0,1,'paragraph'),indent=b.setIndent(2,3,1);
    a.receive([indent]);b.receive([type]);
    assert.equal(a.serialize(),b.serialize());assert.deepEqual(a.tree(),b.tree());
    assert.deepEqual(a.tree().map(n=>n.type),['paragraph','paragraph']);
    assert.deepEqual(openDocument('c',a.serialize()).tree(),a.tree());
    const undo=a.undo();b.receive([undo]);
    assert.deepEqual(a.tree(),b.tree());assert.equal(a.tree()[0].children.length,1);
});

test('concurrent axis deletion does not hide the next cell',()=>{
    const a=openDocument('m',sample()),b=openDocument('b',sample());
    const merge=a.mergeCells(0,0,0,0,1),remove=b.deleteAxis(0,'column',1);
    a.receive([remove]);b.receive([merge]);
    assert.deepEqual(a.marksAt(0).table,[['A','C']]);assert.equal(a.html(),b.html());
});

test('concurrent edits of a merge anchor do not erase its neighbor',()=>{
    const a=openDocument('m',sample()),b=openDocument('z',sample());
    const merge=a.mergeCells(0,0,0,0,1),edit=b.editCells(0,[{row:0,column:0,value:'NEW'}]);
    a.receive([edit]);b.receive([merge]);
    assert.deepEqual(a.marksAt(0).table,[['NEW','B','C']]);assert.equal(a.html(),b.html());
});

test('replacement validates the same text it stores and leaves invalid edits unpublished',()=>{
    const doc=createDocument('a','old'),before=doc.serialize();
    for(const text of [null,false,0,'x\0y','\ud800','a\udc00','\ud800x','\ud800\ud800']){
        assert.throws(()=>doc.replace(0,3,text),RangeError);
        assert.throws(()=>doc.replaceRuns(0,3,[{text,marks:{}}]),RangeError);
        assert.throws(()=>doc.receive([{actor:'b',clock:1,kind:'replace',after:'root',ranges:[],runs:[{text,marks:{}}]}]),RangeError);
        assert.equal(doc.serialize(),before);
    }
    let reads=0;
    doc.replaceRuns(0,2,[{get text(){return ++reads===1?'文字😀':'\0';},marks:{}}],'quote');
    assert.equal(doc.text,'文字😀d');
    assert.equal(openDocument('b',doc.serialize()).text,doc.text);
    doc.replace(0,4,'');
    assert.equal(doc.text,'');
});

test('paragraph boundaries follow edits, Unicode scalars and trailing empty lines',()=>{
    const doc=createDocument('a','😀\n\n中\nlast\n');
    const original=doc.nodeTree().map(n=>n.id);
    function verify(d){
        let start=0;
        for(const [index,text] of d.text.split('\n').entries()){
            const end=start+Array.from(text).length;
            for(let i=start;i<=end;i++){
                const p=d.paragraph(i);
                assert.deepEqual([p.start,p.end,p.index],[start,end,index]);
                assert.equal(d.indexAt(d.byteAt(i)),i);
                assert.equal(d.indexFromUnit(d.unitAt(i)),i);
            }
            start=end+1;
        }
    }
    verify(doc);
    const peer=openDocument('b',doc.serialize());
    const insert=doc.replace(1,1,'A\n🎵\n'),remove=peer.replace(2,3,'');
    doc.receive([remove]);peer.receive([insert]);
    verify(doc);verify(peer);
    assert.deepEqual(peer.nodeTree(),doc.nodeTree());
    assert.equal(doc.nodeTree().at(-1).id,original.at(-1));
    assert.equal(doc.text,'😀A\n🎵\n\n中\nlast\n');
    doc.block(3,4,'heading');
    assert.equal(doc.paragraph(3).type,'heading');
    assert.equal(doc.paragraph(5).type,'paragraph');
    doc.undo();doc.undo();verify(doc);
    assert.equal(doc.text,'😀\n中\nlast\n');
    doc.redo();verify(doc);verify(openDocument('c',doc.serialize()));
});

test('virtual rows keep numbering, object offsets and formatting on out-of-order reads',t=>{
    const doc=createDocument('a','😀\nB\n\n中\n');
    doc.block(0,3,'ordered');
    doc.block(5,6,'ordered');
    doc.format(2,3,{bold:true});
    doc.insertObject(6,'table',[['x','y'],['1','2']]);
    const ui=globalThis.ui;
    t.after(()=>{if(ui===undefined)delete globalThis.ui;else globalThis.ui=ui;});
    globalThis.ui=new Proxy({virtualList:p=>p},{get:(target,k)=>target[k]??((...args)=>[k,...args])});
    let hit;
    const props={document:doc,height:100,onEditCell:(...args)=>hit=args};
    const lazy=RichView(props);
    assert.equal(lazy.count,5);
    const row=lazy.renderItem(3);
    assert.equal(row[2][2],'1.  ');
    assert.equal(row[3][1].id,'layout-table-6');
    row[3][1].onCellClick({row:0,column:1});
    assert.deepEqual(hit,[6,1,1]);
    const second=lazy.renderItem(1);
    assert.equal(second[2][2],'2.  ');
    assert.equal(second[2][3][1].bold,true);
    const eager=RichView({...props,height:undefined});
    for(const i of [4,2,0,3,1])assert.equal(JSON.stringify(lazy.renderItem(i)),JSON.stringify(eager[i+2]));
});
