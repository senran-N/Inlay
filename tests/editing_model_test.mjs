import assert from 'node:assert/strict';
import {createDocument,openDocument,connectDocument,fromHTML,fromMarkdown} from '../src/modules/rich.mjs';
import {createGrid,readTSV} from '../src/modules/grid.mjs';
let seed=203;
function pick(n){seed=(Math.imul(seed,1664525)+1013904223)>>>0;return seed%n;}
function shuffled(list){const l=list.slice();for(let i=l.length-1;i>0;--i){const j=pick(i+1);[l[i],l[j]]=[l[j],l[i]];}return l;}
for(let trial=0;trial<32;trial++){
    const docs=['a','b','c'].map(actor=>createDocument(actor,'一🌼\nBC'));
    for(let i=0;i<48;++i){
        const a=docs[pick(3)],at=pick(a.length+1),end=at+pick(a.length-at+1);
        const op=pick(8);
        if(op===0)a.undo();else if(op===1)a.redo();
        else if(op===2)a.block(at,end,'quote');
        else if(op===3&&at<end)a.format(at,end,{bold:!!pick(2),italic:!!pick(2)});
        else if(op===4)a.receive(shuffled(docs[pick(3)].operations()).slice(0,pick(6)));
        else a.replace(at,end,['🐾','\n','雪','X',''][pick(5)]);
    }
    const all=docs.flatMap(d=>d.operations());
    for(const d of docs){for(const op of shuffled(all))d.receive([op,op]);assert.equal(d.receive(all),0);}
    for(const d of docs.slice(1)){
        assert.equal(d.serialize(),docs[0].serialize());assert.equal(d.html(),docs[0].html());
        assert.deepEqual(openDocument('fresh',d.serialize()).blocks(),d.blocks());
    }
}
const a=createDocument('a','xy'),b=createDocument('b','xy');
a.replace(1,1,'A');b.replace(1,1,'B');
const restored=openDocument('b',b.serialize());restored.undo();assert.equal(restored.text,'xy');restored.redo();
const left=connectDocument(a,p=>right.receive(p)),right=connectDocument(restored,p=>left.receive(p));
left.sync();assert.equal(a.text,'xBAy');assert.equal(a.serialize(),restored.serialize());
left.cursor(2);assert.equal(restored.cursors()[0].head,2);left.close();right.close();
assert.throws(()=>a.format(0,1,{link:'javascript:alert(1)'}));
assert.throws(()=>a.insertObject(0,'image','../foo.jpg'));
const code=createDocument('m','a*b _x_ <q> & [hi]');code.format(0,code.length,{bold:true});
assert.deepEqual(fromMarkdown('r',code.markdown()).blocks(),code.blocks());
const g=createGrid([{key:'left'},{key:'right',readOnly:true}],[['ab','cd']]);
assert.throws(()=>g.paste('new\tx'));assert.equal(g.value,'ab');assert.equal(g.canUndo,false);
assert.throws(()=>readTSV('"unclosed'));assert.throws(()=>g.paste('x\ny'));
console.log('PASS 32 three-replica schedules, 1536 steps, recovery, one-sided sync, formatted punctuation and atomic failure cases');
// Compare the interval projection with an independent plain scalar buffer.
// Repeated letters, surrogate pairs and combining marks must retain identity.
{
    const d=createDocument('writer','aa😀e\u0301a\n正文');
    const ref=Array.from(d.text);
    for(let step=0;step<300;step++){
        const start=pick(ref.length+1),end=Math.min(ref.length,start+pick(4));
        const value=['aa','\n','a','\u0301','😀','🌈','字','مرحبا',''][pick(9)];
        const prev=d.text;
        d.replace(start,end,value);ref.splice(start,end-start,...value);
        if(!(step%5)){d.undo();assert.equal(d.text,prev);d.redo();}
        assert.equal(d.text,ref.join(''));assert.equal(d.length,ref.length);
        for(const i of [0,start,pick(d.length+1),d.length]){
            const prefix=ref.slice(0,i).join('');
            assert.equal(d.unitAt(i),prefix.length);assert.equal(d.byteAt(i),Buffer.byteLength(prefix));
            assert.equal(d.indexAt(d.byteAt(i)),i);assert.equal(d.indexFromUnit(d.unitAt(i)),i);
            assert.equal(d.resolve(d.cursor(i)).head,i);
        }
    }
}
{
    const d=createDocument('editor','before'),before=d.serialize();
    for(const html of ['<p></p>','<ul></ul>','<span style="background-image:url(file)">x</span>',
        '<a href="javascript:bad">x</a>','<img src="../bad.png">','<b>broken','<p>&#0;</p>']){
        assert.throws(()=>d.pasteHTML(0,6,html));assert.equal(d.serialize(),before);
    }
    const src='<h1>风与浪</h1><ol><li>one</li><li>two</li></ol><ul><li data-checked="true">done</li></ul>'+
        '<p><strong><u>A &amp; B</u></strong><span style="background-color:#f9df8b;color:rgb(1,2,3)">明</span></p>';
    d.pasteHTML(0,6,src);const stable=d.blocks();
    assert.deepEqual(fromMarkdown('receiver',d.markdown()).blocks(),stable);
    assert.deepEqual(fromHTML('receiver',d.html()).blocks(),stable);
    d.undo();assert.equal(d.html(),'<p>before</p>');d.redo();assert.deepEqual(d.blocks(),stable);
    const bad={actor:'peer',clock:3,kind:'replace',ranges:[],after:'peer:3:0',runs:[{text:'x',marks:{}}]};
    assert.throws(()=>d.receive([bad]));assert.throws(()=>d.receive([{...bad,after:'root',paragraph:{id:'peer:5:0',type:'title'}}]));
    const cells=[['original']];d.insertObject(d.length,'table',cells);cells[0][0]='changed';
    assert.equal(d.marksAt(d.length-1).table[0][0],'original');
}
{
    const body='a🌊e\u0301b\n'.repeat(12000),a=createDocument('east',body),b=createDocument('west',body);
    const cursor=a.cursor(46001),rev=a.revision;
    a.presence(b.cursor(40000));assert.equal(a.revision,rev);
    a.replace(41000,41000,'123');b.replace(45000,45001,'XYZ');
    const all=a.operations().concat(b.operations());a.receive(all.reverse());b.receive(all);
    assert.equal(a.text,b.text);assert.equal(a.resolve(cursor).head,46006);
    assert.equal(a.byteAt(a.length),Buffer.byteLength(a.text));
    assert.deepEqual(a.search('XYZ'),[{from:45003,to:45006}]);
}
console.log('PASS 300 reference edits, invalid fragments, import/export, 72000-scalar concurrent merge and anchors');

{
    const d=createDocument('left','1234567890'),other=createDocument('right','1234567890');
    const first=d.format(0,8,{bold:true,italic:true});assert.deepEqual(first.ranges,[['seed:1:0',8]]);
    d.format(3,6,{bold:false});other.format(4,10,{underline:true});other.replace(7,7,'!');
    const ref=other.cursor(8);d.receive(other.operations().reverse());
    assert.equal(d.text,'1234567!890');assert.equal(d.resolve(ref).head,8);
    assert.equal(d.marksAt(4).bold,false);assert.equal(d.marksAt(4).underline,true);
    assert.equal(d.marksAt(6).bold,true);assert.deepEqual(d.marksAt(7),{});
    assert.equal(d.marksAt(8).bold,true);assert.equal(d.marksAt(9).bold,undefined);
    const r=d.replace(2,10,'');assert.equal(d.text,'120');assert.equal(d.resolve(ref).head,2);
    other.receive([r]);other.receive(d.operations().reverse());assert.equal(other.html(),d.html());
    d.undo();other.receive(d.operations());assert.equal(other.html(),d.html());assert.equal(other.resolve(ref).head,8);
    const before=d.serialize();
    for(const bad of [[['root',2]],[['seed:1:0',-1]],[['seed:1:0',0.5]],[['seed:1:8',Number.MAX_SAFE_INTEGER]]])
        assert.throws(()=>d.receive([{actor:'z',clock:20,kind:'format',ranges:bad,format:{italic:true}}]));
    assert.equal(before,d.serialize());
    for(const schema of [1,2,3,4,5,7])assert.throws(()=>openDocument('author',JSON.stringify({schema,operations:[]})),/schema/);
    assert.equal(JSON.parse(before).schema,6);
    assert.throws(()=>d.receive([{actor:'z',clock:20,kind:'format',ranges:['seed:1:1'],format:{bold:true}}]),/interval/);
}
console.log('PASS interval overlaps, remote children, invalid ranges, rejected old schemas and selective undo');

{
    const source=createDocument('source','seed'),peer=createDocument('peer','seed');
    const list=[];
    for(let i=0;i<120;i++)list.push(source.replace(source.length,source.length,'x'));
    peer.receive([...list.slice(0,27),...list.slice(28,93),...list.slice(94)].reverse());
    const sent=[],requests=[];
    const a=connectDocument(source,msg=>{sent.push(msg);b.receive(msg);});
    const b=connectDocument(peer,msg=>{requests.push(msg);a.receive(msg);});
    b.sync();assert.equal(source.serialize(),peer.serialize());
    assert.deepEqual(requests[0].seen,[['seed',1,1],['source',2,28],['source',30,94],['source',96,121]]);
    assert.deepEqual(sent[0].ops,[list[27],list[93]]);
    assert.deepEqual(sent[1].seen,[['seed',1,1],['source',2,121]]);
    const n=sent.length;
    source.operations=()=>assert.fail('normal edit must not read full history');
    const op=source.format(1,2,{underline:true});
    assert.equal(sent.length,n+1);assert.deepEqual(sent[n].ops,[op]);
    assert.deepEqual(op.ranges,[['seed:1:1',1]]);
    assert.equal(peer.marksAt(1).underline,true);
    sent[n].ops[0].ranges[0][1]=30;
    assert.equal(source.serialize(),peer.serialize());
    const stable=source.serialize();
    for(const packet of [{kind:'ops',ops:[]},{kind:'sync',schema:2,seen:[]},
        {kind:'sync',schema:6,seen:[['a',1,20],['a',19,21]]},
        {kind:'sync',schema:6,seen:[['a',-1,5]]},
        {kind:'ops',schema:6,ops:[{actor:'old',clock:4,ids:[],after:'root',text:'X',marks:{}}]}])
        assert.throws(()=>a.receive(packet));
    assert.equal(source.serialize(),stable);
    b.close();a.close();a.close();
}
{
    const d=createDocument('local','a'.repeat(90000)+'🌲雪'),tail=d.cursor(d.length);
    d.replace(0,0,'👩‍🚀');d.replace(3,8,'❤');d.format(1,100,{bold:true});
    assert.equal(d.resolve(tail).head,d.length);
    for(const i of [0,1,2,3,4,100,d.length-1,d.length]){
        const prefix=Array.from(d.text).slice(0,i).join('');
        assert.equal(d.byteAt(i),Buffer.byteLength(prefix));assert.equal(d.unitAt(i),prefix.length);
        assert.equal(d.indexAt(d.byteAt(i)),i);assert.equal(d.indexFromUnit(d.unitAt(i)),i);
    }
    const large='unique-phrase-'.repeat(1000);
    const op=d.replaceRuns(0,d.length,[{text:large,marks:{italic:true}}]);
    assert.equal(op.kind,'replace');assert.equal('text' in op,false);
    assert.equal(d.serialize().split(large).length,2);
    const before=d.serialize();op.runs[0].text='changed';assert.equal(d.serialize(),before);
    assert.equal(openDocument('new',before).text,large);
}
console.log('PASS schema 6, sparse reconnect, operation isolation, Unicode piece offsets and single-copy runs');
