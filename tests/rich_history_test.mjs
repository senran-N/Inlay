import {test} from 'node:test';
import assert from 'node:assert/strict';
import {createDocument,openDocument,compactDocument,RichView,RichEditor} from '../src/modules/rich.mjs';

test('local edits and their inverses agree with replay at character and paragraph boundaries',()=>{
    const d=createDocument('a','a🎵\n\n文z');
    d.format(1,2,{bold:true});
    d.block(3,4,'ordered');
    const endpoints=[d.cursor(0,d.length),d.cursor(2,3)];
    let seed=7123619;
    const random=n=>(seed=(Math.imul(seed,1664525)+1013904223)>>>0)%n;
    function verify(){
        const replay=openDocument('a',d.serialize());
        assert.equal(d.text,replay.text);
        assert.deepEqual(d.blocks(),replay.blocks());
        assert.deepEqual(d.nodeTree(),replay.nodeTree());
        assert.equal(d.canUndo,replay.canUndo);assert.equal(d.canRedo,replay.canRedo);
        for(const pos of endpoints)assert.deepEqual(d.resolve(pos),replay.resolve(pos));
        for(let i=0;i<=d.length;i++){
            assert.deepEqual(d.paragraph(i),replay.paragraph(i));
            assert.deepEqual(d.cursor(i),replay.cursor(i));
            assert.equal(d.byteAt(i),replay.byteAt(i));
            assert.equal(d.unitAt(i),replay.unitAt(i));
            assert.equal(d.indexAt(d.byteAt(i)),i);
            assert.equal(d.indexFromUnit(d.unitAt(i)),i);
            if(i<d.length)assert.deepEqual(d.marksAt(i),replay.marksAt(i));
        }
    }
    for(let n=0;n<65;n++){
        const a=random(d.length+1),b=a+random(d.length+1-a);
        if(n%10===0)endpoints.push(d.cursor(a,b));
        const texts=['','é','\n','🎵\nא','\n\n','ab中'];
        if(n%7===0)d.replaceRuns(a,b,[{text:'A\n',marks:{block:'quote'}},{text:'😀',marks:{italic:true}}]);
        else d.replace(a,b,texts[random(texts.length)],n%2?{bold:true}:{});
        verify();
        if(n%5===0){d.undo();verify();if(n%10===0){d.redo();verify();}}
    }
    while(d.canUndo){d.undo();verify();}
    assert.equal(d.text,'a🎵\n\n文z');
    while(d.canRedo){d.redo();verify();}
});

test('remote edits preserve hidden anchors, concurrent children and selective undo',()=>{
    const a=createDocument('a','abc'),b=createDocument('b','abc');
    const old=b.cursor(2),x=a.replace(1,2,'😀');
    const child=b.replace(2,2,'!');
    a.receive([child]);b.receive([x]);
    assert.equal(a.text,'a😀!c');assert.equal(b.text,a.text);
    const y=a.replace(1,3,'AB');b.receive([y]);
    const z=b.replace(2,2,'?');a.receive([z]);
    b.receive([a.undo()]);
    assert.equal(b.text,a.text);assert.equal(a.text,'a?😀!c');
    for(const doc of [a,b]){
        const replay=openDocument(doc.actor,doc.serialize());
        assert.deepEqual(doc.resolve(old),replay.resolve(old));
        assert.equal(doc.text,replay.text);
        assert.equal(doc.receive([x,y,z]),0);
    }
    const bad={...x,clock:100,after:'root',runs:[{text:'\0',marks:{}}]};
    const valid=a.replace(0,1,'Z'),before=b.serialize();
    assert.throws(()=>b.receive([valid,bad]),RangeError);
    assert.equal(b.serialize(),before);
    b.receive([valid]);assert.equal(b.serialize(),a.serialize());
});

test('an existing virtual list keeps its snapshot when a later edit changes line boundaries',t=>{
    const old=globalThis.ui;
    t.after(()=>{if(old===undefined)delete globalThis.ui;else globalThis.ui=old;});
    globalThis.ui={virtualList:p=>p,col:(_,child)=>child};
    const doc=createDocument('a','a\nb\n');
    const render=()=>RichView({document:doc,height:100,nodeViews:{paragraph:({text})=>text}});
    const rows=render();
    doc.replace(1,3,'\n🎵\nx');doc.replace(doc.length,doc.length,'tail');
    assert.equal(rows.count,3);assert.deepEqual([0,1,2].map(rows.renderItem),['a','b','']);
    assert.deepEqual([0,1,2,3].map(render().renderItem),['a','🎵','x','tail']);
});

test('post-undo operations have the same wire identity after reopening',()=>{
    for(const text of ['','t','🎵\n']){
        const live=createDocument('a','abcdef');
        live.replace(1,3,text);live.undo();
        const resumed=openDocument('a',live.serialize());
        const op=live.replace(0,6,'end');
        assert.deepEqual(resumed.replace(0,6,'end'),op);
        assert.equal(resumed.receive([op]),0);
        assert.equal(live.serialize(),resumed.serialize());
    }
});

test('RichEditor keeps byte spans and empty list markers after plain paragraphs',t=>{
    let paint;
    const hooks={useState:v=>[v,()=>{}],useEffect:()=>{},useMemo:f=>f(),useRef:current=>({current}),
        ui:new Proxy({},{get:(_,kind)=>props=>{if(kind==='input'&&props.multiline)paint=props.highlights;}})};
    for(const [key,value] of Object.entries(hooks)){
        const old=Object.getOwnPropertyDescriptor(globalThis,key);
        t.after(()=>old?Object.defineProperty(globalThis,key,old):delete globalThis[key]);
        globalThis[key]=value;
    }
    const prefix='x\n'.repeat(9997),at=prefix.length,d=createDocument('a',prefix+'😀\n\n中');
    d.block(at,d.length,'ordered');d.format(at,d.length,{bold:true});
    RichEditor({id:'pad',document:d});
    const marker=(offset,marker)=>({offset,length:0,marker,color:'secondary'});
    const bold=(offset,length)=>({offset,length,bold:true,italic:false,underline:false,strikethrough:false,code:false,atomic:false,object:false});
    assert.deepEqual(paint,[marker(at,1),bold(at,4),marker(at+5,2),marker(at+6,3),bold(at+6,3)]);
});

test('a dense plain checkpoint fits a single storage value and keeps empty paragraphs',()=>{
    const text='x\n\n'.repeat(10000),doc=createDocument('a',text);
    doc.replace(0,1,'old');doc.undo();
    const packed=compactDocument(doc);
    assert.ok(Buffer.byteLength(packed)<65536);
    const loaded=openDocument('b',packed);
    assert.equal(loaded.text,text);
    assert.equal(loaded.paragraph(loaded.length).index,20000);
    assert.equal(loaded.canUndo,false);
    assert.equal(doc.canRedo,true);
    assert.ok(!packed.includes('old'));
});

test('a sparse checkpoint preserves block styles, adjacent objects and UTF-16 offsets',()=>{
    const d=createDocument('a','x\n\n'.repeat(10000)+'尾🎵');
    d.block(0,1,'heading');d.block(2,3,'quote');d.format(0,1,{bold:true});
    d.insertObject(4,'embed','card');d.insertObject(5,'embed','card');
    d.insertObject(d.length,'table',[['题','A'],['值','B']]);
    d.editCells(d.length-1,[{row:1,column:0,value:'new'}]);
    const packed=compactDocument(d),peer=openDocument('b',packed);
    assert.ok(Buffer.byteLength(packed)<65536);
    assert.equal(peer.text,d.text);
    assert.deepEqual(peer.blocks(),d.blocks());
    assert.equal(compactDocument(peer),packed);
});

test('packed suffixes restore both writers, hidden anchors, and a new branch after undo',()=>{
    const doc=createDocument('a','head');
    doc.format(0,2,{italic:true});
    const stale=[];
    for(const ch of ['😀','\n','A','中']){
        doc.replace(doc.length,doc.length,ch);
        stale.push(doc.cursor(doc.length));
        doc.replace(doc.length-1,doc.length,'');
    }
    doc.undo();doc.undo();doc.redo();
    const restored=openDocument('a',doc.serialize()),peer=openDocument('b',doc.serialize());
    assert.equal(peer.canUndo,false);
    assert.deepEqual(restored.operations(),doc.operations());
    assert.deepEqual(peer.blocks(),doc.blocks());
    for(const anchor of stale)assert.deepEqual(restored.resolve(anchor),doc.resolve(anchor));
    for(const action of ['redo','undo','undo','undo','redo']){
        assert.deepEqual(restored[action](),doc[action]());
        assert.deepEqual(restored.blocks(),doc.blocks());
    }
    assert.deepEqual(restored.replace(restored.length,restored.length,'!'),doc.replace(doc.length,doc.length,'!'));
    assert.equal(restored.canRedo,false);
    peer.receive(restored.operations());
    assert.equal(peer.serialize(),doc.serialize());
    const child={actor:'b',clock:100,kind:'replace',ranges:[],after:stale[0].anchor,runs:[{text:'x',marks:{}}]};
    restored.receive([child]);peer.receive([child]);
    assert.equal(restored.text,peer.text);assert.ok(peer.text.includes('x'));
});

test('archive validation rejects ambiguous clocks, malformed records and invalid Unicode',()=>{
    const g=['a',1,['root','x']];
    for(const groups of [null,[[]],[['',1,'x']],[g,g],[['a',1,['root','a'],'x'],['a',2,'z']],
        [['a',Number.MAX_SAFE_INTEGER-1,['root','x'],'x']],[['a',0,['root','a']]],
        [['a',1,'x']],[['a',1,['root','\ud800']]],[['a',1,['root','\0']]],
        [['a',1,['root','a'],0]],[['a',1,['root','a'],2]],[['a',1,['root','a'],['root',1]]],
        [['a',1,['root','a'],[]]],[['a',1,['root','a'],['root','a:1:0',0]]],
        [['a',1,{actor:'b',clock:1,kind:'replace',ranges:[],after:'root',runs:[]}]]]){
        assert.throws(()=>openDocument('a',JSON.stringify({schema:6,groups})),RangeError);
    }
});

test('large clock gaps stay sparse and exported operations cannot mutate shared runs',()=>{
    const a=createDocument('a','a'),b=createDocument('b');
    const op=a.replace(1,1,'😀');
    const late={...op,clock:2**40,after:'a:2:0'};
    b.receive([late,...a.operations()]);a.receive([late]);
    const archive=b.serialize();
    assert.ok(archive.length<256);assert.equal(a.serialize(),archive);
    const loaded=openDocument('a',archive),ops=loaded.operations();
    ops[1].runs[0].marks.bold=true;ops[2].ranges.push(['root',1]);
    assert.equal(loaded.serialize(),archive);
    assert.deepEqual(loaded.operations(),a.operations());
    assert.deepEqual(loaded.undo(),a.undo());assert.equal(loaded.text,'a😀');
});

test('alternating writers recover selective undo across clock gaps and a formatted prefix',()=>{
    const a=createDocument('a','a'),b=createDocument('b','a');
    b.receive([a.format(0,1,{bold:true})]);
    for(let i=0;i<40;i++){
        const writer=i%2?b:a,other=i%2?a:b;
        other.receive([writer.replace(writer.length,writer.length,i%2?'\n':'😀')]);
    }
    const saved=a.serialize();assert.equal(b.serialize(),saved);
    const x=openDocument('a',saved),y=openDocument('b',saved);
    assert.deepEqual(x.undo(),a.undo());assert.deepEqual(y.undo(),b.undo());
    assert.deepEqual(x.blocks(),a.blocks());assert.deepEqual(y.blocks(),b.blocks());
    x.receive(y.operations());y.receive(x.operations());
    assert.equal(x.serialize(),y.serialize());
    assert.deepEqual(x.blocks(),y.blocks());
    assert.equal(x.marksAt(0).bold,true);
});

test('adjacent insert IDs survive slicing, paragraph lookup, Unicode offsets and a retained preview',t=>{
    const old=globalThis.ui;
    t.after(()=>{if(old===undefined)delete globalThis.ui;else globalThis.ui=old;});
    globalThis.ui={virtualList:p=>p,col:(_,child)=>child};
    const d=createDocument('a'),letters=Array.from('A中😀\n'.repeat(96));
    letters.forEach((ch,i)=>d.replace(i,i,ch));
    const rows=RichView({document:d,height:80,nodeViews:{paragraph:({text})=>text}});
    const restored=openDocument('a',d.serialize());
    for(const doc of [d,restored]){
        for(let i=0;i<letters.length;i++){
            const prefix=letters.slice(0,i+1).join('');
            assert.equal(doc.cursor(i+1).head,'a:'+(i+1)+':0');
            assert.equal(doc.byteAt(i+1),Buffer.byteLength(prefix));
            assert.equal(doc.unitAt(i+1),prefix.length);
            assert.equal(doc.indexAt(doc.byteAt(i+1)),i+1);
        }
        const removed=doc.replace(61,136,'Z');
        assert.deepEqual(removed.ranges,Array.from({length:75},(_,i)=>['a:'+(i+62)+':0',1]));
        assert.equal(doc.cursor(63).head,'a:137:0');
        doc.undo();assert.equal(doc.text,letters.join(''));
        doc.format(126,130,{bold:true});
        assert.equal(doc.marksAt(129).bold,true);assert.equal(doc.marksAt(130).bold,undefined);
        assert.equal(doc.nodeTree()[32].id,'a:128:0');
    }
    assert.equal(rows.renderItem(32),'A中😀');
    assert.equal(d.serialize(),restored.serialize());
    assert.deepEqual(d.blocks(),openDocument('peer',d.serialize()).blocks());
});

test('grouped history replays toggles across chunk boundaries and late children of an erased anchor',()=>{
    const d=createDocument('a');
    for(let i=0;i<256;i++)d.replace(i,i,i%2?'😀':'\n');
    for(let i=0;i<131;i++)d.undo();
    const reopened=openDocument('a',d.serialize());
    assert.equal(reopened.text,d.text);assert.equal(reopened.paragraph(125).index,63);
    while(d.canRedo)assert.deepEqual(reopened.redo(),d.redo());
    assert.equal(reopened.text,d.text);
    const x=reopened.replace(256,256,'x'),erased=reopened.cursor(257);
    const del=reopened.replace(256,257,'');
    reopened.format(0,1,{bold:true});
    const peer=openDocument('peer',reopened.serialize());
    peer.presence(erased);
    assert.equal(peer.cursors()[0].head,256);
    const child={actor:'other',clock:900,kind:'replace',after:erased.head,ranges:[],runs:[{text:'!',marks:{}}]};
    peer.receive([child]);assert.equal(peer.text,d.text+'!');
    assert.equal(peer.resolve(erased).head,256);
    assert.equal(peer.receive([x,del]),0);
    const undo={actor:'a',clock:901,kind:'toggle',target:del.clock,enabled:false};
    peer.receive([{...undo,clock:902,enabled:true},undo]);
    assert.equal(peer.text,d.text+'!');
    peer.receive([{...undo,clock:903}]);assert.equal(peer.text,d.text+'x!');
    assert.equal(openDocument('a',peer.serialize()).text,peer.text);
});
