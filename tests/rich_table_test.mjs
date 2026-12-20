import assert from 'node:assert/strict';
import {createDocument,openDocument,connectDocument,fromHTML,fromMarkdown} from '../src/modules/rich.mjs';

const src=createDocument('rootAuthor');
const initial=[['A','B'],['0','0']];
const original=src.insertObject(0,'table',initial);
const replica=name=>openDocument(name,src.serialize());
const values=(d,i=0)=>d.marksAt(i).table;
const a=replica('a'),b=replica('b');
const left=a.editCells(0,[{row:1,column:0,value:'1'}]);
const right=b.editCells(0,[{row:1,column:1,value:'2'}]);
a.receive([right,right]);b.receive([left]);
assert.equal(a.length,1,'concurrent cell edits must keep one table');
assert.deepEqual(values(a),[['A','B'],['1','2']]);
assert.equal(a.serialize(),b.serialize());
assert.equal(left.kind,'cells');assert.equal(left.changes.length,1);
const restored=openDocument('a',a.serialize());
b.receive([restored.undo()]);assert.deepEqual(values(b),[['A','B'],['0','2']]);
restored.redo();assert.deepEqual(values(restored),values(a));
{
    const x=replica('east'),y=replica('west');
    const p=x.editCells(0,[{row:0,column:1,value:'日期'},{row:1,column:1,value:'春'}]);
    const q=y.editCells(0,[{row:1,column:1,value:'夏'}]);
    const before=x.cursor(0,1);
    x.replace(0,0,'🌊');x.receive([q]);y.receive(x.operations().reverse());
    assert.deepEqual(values(x,1),[['A','日期'],['0','夏']]);
    assert.deepEqual(x.blocks(),y.blocks());
    assert.equal(x.resolve(before).head,2);
    const fresh=createDocument('fresh');fresh.receive([q,p]);assert.equal(fresh.length,0);
    fresh.receive([original]);assert.deepEqual(values(fresh),values(x,1));
    x.receive([y.undo()]);assert.equal(values(x,1)[1][1],'春');
    x.replace(1,2,'');assert.equal(x.text,'🌊');x.undo();assert.equal(values(x,1)[1][1],'春');
    p.changes[0].value='mutation';assert.equal(values(x,1)[0][1],'日期');
}
{
    const x=replica('x'),y=replica('y');
    const insert=x.insertAxis(0,'row',1);
    x.editCells(0,[{row:1,column:0,value:'inserted'}]);
    y.insertAxis(0,'column',1);y.editCells(0,[{row:1,column:2,value:'moved'}]);
    const z=createDocument('late');for(const op of [...x.operations(),...y.operations()].reverse())z.receive([op,op]);
    x.receive(y.operations());y.receive(x.operations());
    assert.deepEqual(values(z),[['A','','B'],['inserted','',''],['0','','moved']]);
    assert.deepEqual(values(y),values(z));assert.equal(x.serialize(),z.serialize());
    const drop=x.deleteAxis(0,'row',2);y.editCells(0,[{row:2,column:1,value:'kept'}]);
    x.receive(y.operations());y.receive([drop]);assert.equal(values(y).length,2);
    y.receive([x.undo()]);assert.deepEqual(values(y)[2],['0','kept','moved']);
    assert.throws(()=>x.deleteAxis(0,'column',0),RangeError);
    assert.throws(()=>x.insertAxis(0,'row',99),RangeError);
    assert.throws(()=>x.receive([{...insert,actor:'invalid',after:'x:1234567'}]),RangeError);
}
{
    const d=replica('bad'),snap=d.serialize();
    const cell={row:1,column:1,value:'secret'};
    for(const c of [{...cell,row:9},{...cell,column:-1},{...cell,value:'\0'},{...cell,value:2}])
        assert.throws(()=>d.editCells(0,[cell,c]),RangeError);
    for(const bad of [{...left,table:'root'},{...left,changes:[]},{...left,changes:[cell,cell]},
        {...left,changes:[{...cell,row:1.5}]},{...left,changes:[{...cell,column:'future:88'}]}])
        assert.throws(()=>d.receive([right,bad]),RangeError);
    assert.equal(d.serialize(),snap);
    const channel=connectDocument(d,()=>{});
    assert.throws(()=>channel.receive({kind:'ops',schema:3,ops:[left]}),RangeError);
    assert.throws(()=>openDocument('local',JSON.stringify({schema:3,operations:[original]})),RangeError);
    assert.equal(d.serialize(),snap);
}
console.log('PASS one table, independent cell writes, reordered delivery, stable row and column identities, selective undo, rejected invalid batches');
{
    const cells=[['姓名','Note'],['🌊 | e\u0301','A&B <x>'],['','C:\\tmp\\|']];
    const doc=createDocument('author');doc.insertObject(0,'table',cells);
    const html='<table><thead><tr><th>姓名</th><th>Note</th></tr></thead><tbody>'+
        '<tr><td>🌊 | e\u0301</td><td>A&amp;B &lt;x&gt;</td></tr><tr><td></td><td>C:\\tmp\\|</td></tr></tbody></table>';
    assert.equal(doc.html(),html);assert.equal(doc.copy(0,1).html,html);
    assert.equal(doc.markdown(),'| 姓名 | Note |\n| --- | --- |\n| 🌊 \\| e\u0301 | A&amp;B &lt;x&gt; |\n|  | C:\\\\tmp\\\\\\| |');
    const roundTrip=d=>{
        assert.deepEqual(fromHTML('reader',d.html()).blocks(),d.blocks());
        assert.deepEqual(fromMarkdown('reader',d.markdown()).blocks(),d.blocks());
    };
    roundTrip(doc);
    assert.deepEqual(fromHTML('reader','<TABLE>\n<tr><td>A &amp; B</td><td>&#x1F30A;</td></tr>\n</TABLE>').marksAt(0).table,[['A & B','🌊']]);
    assert.deepEqual(fromMarkdown('reader','A | B\r\n:--- | ---:\r\nx\\|y | z\r\n').marksAt(0).table,[['A','B'],['x|y','z']]);
    const rich=createDocument('writer','before\n\nafter');
    rich.pasteHTML(7,7,html);assert.equal(rich.text,'before\n\ufffc\nafter');
    assert.deepEqual(rich.marksAt(7).table,cells);roundTrip(rich);
    rich.replaceMarkdown(7,8,'| H |\n| --- |\n| 42 |');
    assert.deepEqual(rich.marksAt(7).table,[['H'],['42']]);rich.undo();assert.deepEqual(rich.marksAt(7).table,cells);
    const spaces=createDocument('spaces');spaces.insertObject(0,'table',[['  a \r\n b\t ','**x**','&amp;','\\','']]);
    roundTrip(spaces);
    doc.format(0,1,{bold:true});assert.match(doc.html(),/data-object=/);roundTrip(doc);
    const mixed=createDocument('mixed','a|b');mixed.insertObject(1,'table',cells);
    assert.match(mixed.markdown(),/data-object=/);assert.match(mixed.html(),/data-object=/);roundTrip(mixed);
    const adjacent=createDocument('pair','\n');
    adjacent.insertObject(0,'table',[['left']]);adjacent.insertObject(2,'table',[['right']]);roundTrip(adjacent);
    assert.deepEqual(fromHTML('reader','<table><tbody><tr><td>1</td></tr></tbody></table>').marksAt(0).table,[['1']]);
    assert.deepEqual(fromHTML('spanned','<table><tbody><tr><td colspan="2">x</td></tr><tr><td>y</td><td>z</td></tr></tbody></table>').marksAt(0).table,[['\uE0011x2\uE002x','\uE000'],['y','z']]);
    assert.deepEqual(fromMarkdown('reader','| A | B |\n| --- | --- |\n| x\\\\| y |').marksAt(0).table,[['A','B'],['x\\','y']]);
    const before=rich.serialize();
    for(const bad of ['<table></table>','<table onclick="bad()"><tr><td>x</td></tr></table>',
        '<table><tr><td><b>x</b></td></tr></table>',
        '<table><tr><td><script>x</script></td></tr></table>','<table><tr><td>x</th></tr></table>',
        '<table><tr><td>x</td></tr>lost</table>','<table><tbody><tr><td>x</td></tr></table>',
        '<table><tr><td>a</td></tr><tr><td>b</td><td>c</td></tr></table>']){
        assert.throws(()=>rich.pasteHTML(0,1,bad),RangeError);assert.equal(rich.serialize(),before);
    }
    for(const bad of ['| A | B |\n| --- |','A | B\n--- | ---\nonly one','| A |\n| --- |\n| 1 | 2 |',
        '| A |\n| --- |\n| <img src="bad"> |']){
        assert.throws(()=>rich.replaceMarkdown(0,1,bad),RangeError);assert.equal(rich.serialize(),before);
    }
}
