import assert from 'node:assert/strict';
import {createDocument,openDocument,fromHTML} from '../src/modules/rich.mjs';
const cover='\uE000',anchor='\uE001';
const doc=createDocument('m');
doc.insertObject(0,'table',[['A','B'],['C','D']]);
const cells=()=>doc.marksAt(0).table;
const original=JSON.stringify(cells());
// Merge two header cells, split, undo/redo and snapshot round trip.
doc.mergeCells(0,0,0,0,1);
assert.equal(cells()[0][1],cover);assert.ok(cells()[0][0].startsWith(anchor));assert.ok(cells()[0][0].includes('A B'));
const merged=JSON.stringify(cells());
assert.throws(()=>doc.mergeCells(0,0,0,0,1),/Only unmerged|unmerged/);
assert.equal(JSON.stringify(cells()),merged);
doc.splitCell(0,0,0);
assert.deepEqual(cells()[0],['A B','']);assert.deepEqual(cells()[1],['C','D']);
doc.undo();assert.deepEqual(cells()[0],JSON.parse(merged)[0]);
doc.undo();assert.equal(JSON.stringify(cells()),original);
doc.redo();doc.redo();assert.deepEqual(cells()[0],['A B','']);
doc.mergeCells(0,0,0,0,1);
// HTML exports true colspan/rowspan and reimports spans; Markdown flattens spans to visible anchor text + blank covered cells.
assert.ok(doc.html().includes('<th colspan="2">A B</th>'));
assert.equal(doc.markdown(),'| A B |  |\n| --- | --- |\n| C | D |');
const htmlRound=openDocument('html',fromHTML('html-doc',doc.html()).serialize());
assert.equal(htmlRound.marksAt(0).table[0][0],anchor+'1x2'+'\uE002A B');
assert.equal(htmlRound.marksAt(0).table[0][1],cover);
// Rectangular merge and invalid input atomicity.
const beforeInvalid=doc.serialize();
assert.throws(()=>doc.mergeCells(0,-1,0,0,1),/outside table/);
assert.throws(()=>doc.splitCell(0,0,1),/not a merged/);
assert.throws(()=>doc.splitCell(0,5,5),/Invalid merged/);
assert.equal(doc.serialize(),beforeInvalid);
const rect=createDocument('r');rect.insertObject(0,'table',[['A','B'],['C','D']]);
rect.mergeCells(0,0,0,1,1);
assert.ok(rect.marksAt(0).table[0][0].includes(anchor+'2x2'));
assert.equal(rect.marksAt(0).table[0][1],cover);assert.equal(rect.marksAt(0).table[1][0],cover);assert.equal(rect.marksAt(0).table[1][1],cover);
assert.ok(rect.html().includes('<th colspan="2" rowspan="2">A B C D</th>'));
const rectBack=openDocument('rect-html',fromHTML('rh',rect.html()).serialize());
assert.deepEqual(rectBack.marksAt(0).table,rect.marksAt(0).table);
const restored=openDocument('copy',rect.serialize());
assert.deepEqual(restored.marksAt(0).table,rect.marksAt(0).table);
// Concurrent merge and independent edit converge after reversed/duplicate delivery.
const a=openDocument('a',originalJson()),b=openDocument('b',originalJson());
function originalJson(){const d=createDocument('o');d.insertObject(0,'table',[['A','B'],['C','D']]);return d.serialize();}
a.mergeCells(0,0,0,0,1);b.editCells(0,[{row:1,column:1,value:'Z'}]);
a.receive(b.operations().reverse());b.receive(a.operations().slice().reverse());a.receive(b.operations());
assert.equal(a.serialize(),b.serialize());
assert.equal(a.marksAt(0).table[1][1],'Z');assert.ok(a.marksAt(0).table[0][0].includes('A B'));
assert.deepEqual(a.marksAt(0).table.map(r=>r.map(v=>v===cover?'':v.replace(/^\uE001[^\uE002]*\uE002/,''))), [['A B',''],['C','Z']]);
console.log('PASS table merge/split UI model markers, rectangular split, undo/redo, atomic rejection, snapshot and concurrent merge/edit convergence');
