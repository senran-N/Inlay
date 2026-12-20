import assert from 'node:assert/strict';
import {test} from 'node:test';
import {createGrid,createWindowedGrid,readTSV} from '../src/modules/grid.mjs';

test('copy preserves single empty cells and trailing empty rows without triggering fill',()=>{
    const column=[{key:'text'}];
    for(const values of [[['']], [['a'],['']], [['a'],[''],['']]]){
        const source=createGrid(column,values);
        const target=createGrid(column,values.map(()=>['old']));
        source.select(values.length-1,0,true);
        target.select(values.length-1,0,true);
        const text=source.copy();
        assert.notEqual(text,'');
        assert.deepEqual(readTSV(text),values);
        target.paste(text);
        assert.deepEqual(target.values,values);
    }
    assert.deepEqual(readTSV('a\r\n'),[['a']]);
});

const columns=[{key:'name'},{key:'id',fixed:'left',readOnly:true}];
const rows=({start,count})=>Array.from({length:count},(_,i)=>['item '+(start+i),start+i]);
const source={rowCount:1_000_000,pageSize:3,load:rows};

test('one million rows, bounded requests, global edits and persistent column order',()=>{
    const requests=[], saved=new Map(), validated=[];
    const model=createWindowedGrid([
        {...columns[0],validate:(value,row)=>{validated.push(row);if(!value)return 'name required';}},columns[1]
    ],{...source,load(req){
        requests.push(req);
        assert.ok(req.count<=3);
        return rows(req).map(([name,id])=>[saved.get(id)??name,id]);
    },commit(changes){for(const c of changes)saved.set(c.row,c.value);return true;}});
    assert.equal(model.rowCount,1_000_000);
    const first=model.state.grid;
    assert.deepEqual(first.display,[[0,'item 0'],[1,'item 1'],[2,'item 2']]);
    first.reorder(1,0);
    model.request(999_998);
    const g=model.state.grid;
    assert.equal(model.state.start,999_996);
    assert.deepEqual(g.columns.map(c=>c.key),['name','id']);
    g.select(2,0);
    const change={row:999_998,column:0,key:'name',previous:'item 999998',value:'changed'};
    assert.deepEqual(g.edit('changed'),[change]);
    assert.deepEqual(validated,[999_998]);
    assert.equal(model.state.updated,1);
    assert.deepEqual(g.undo(),[{...change,value:change.previous,previous:change.value}]);
    assert.deepEqual(g.redo(),[change]);
    assert.throws(()=>g.paste('a\nb'),RangeError);
    assert.equal(g.value,'changed');
    assert.throws(()=>first.edit('stale'),RangeError);
    assert.throws(()=>first.pin(0,'right'),RangeError);
    model.request(999_999);
    assert.deepEqual(model.state.grid.display,[['item 999999',999_999]]);
    assert.equal(model.state.grid.canUndo,false);
    model.request(999_998);
    assert.equal(model.state.grid.values[2][0],'changed');
    assert.deepEqual(requests.map(r=>[r.start,r.count,r.requestId]),[
        [0,3,1],[999_996,3,2],[999_999,1,3],[999_996,3,4]
    ]);
});

test('bounded paste, quoted fields, and isolated provider snapshots',()=>{
    const data=[['x',1],['y',2]];
    const model=createWindowedGrid(columns,{...source,rowCount:2,load:()=>data,commit:()=>true});
    const g=model.state.grid;
    data[0][0]='outside';
    assert.deepEqual(g.values,[['x',1],['y',2]]);
    g.select(0,1);
    assert.throws(()=>g.paste('a\n'.repeat(100000)),RangeError);
    assert.throws(()=>g.paste('a\t'.repeat(100000)),RangeError);
    assert.equal(g.canUndo,false);
    assert.deepEqual(g.paste('"a\tb"\r\n"c\nd"\r\n').map(c=>c.value),['a\tb','c\nd']);
    assert.equal(data[1][0],'y');
});

test('a rejected transaction leaves cells and history untouched',()=>{
    let accept=true;
    const commits=[];
    const model=createWindowedGrid(columns,{...source,commit(tx){commits.push(tx);return accept;}});
    model.request(6);
    const g=model.state.grid;
    g.select(0,1);
    assert.throws(()=>g.transact([{row:0,column:1,value:'A'},{row:1,column:0,value:0}]),RangeError);
    assert.equal(commits.length,0);
    g.paste('A\nB');
    assert.deepEqual(commits[0].map(c=>c.row),[6,7]);
    assert.equal(model.state.updated,2);
    commits[0][0].value='tampered';
    accept=false;
    assert.throws(()=>g.undo(),RangeError);
    assert.equal(g.canUndo,true);
    assert.equal(g.value,'A');
    accept=true;
    g.undo();
    assert.equal(g.value,'item 6');
    accept=false;
    assert.throws(()=>g.redo(),RangeError);
    assert.throws(()=>g.edit('C'),RangeError);
    assert.equal(g.canRedo,true);
    assert.equal(g.canUndo,false);
    accept=true;
    g.redo();
    assert.equal(g.value,'A');
});

test('newest request wins, even after returning to the same page',async()=>{
    const pending=[],events=[];
    const model=createWindowedGrid(columns,{...source,load:()=>new Promise((resolve,reject)=>pending.push({resolve,reject}))});
    assert.equal(model.state.status,'loading');
    const stop=model.subscribe(()=>events.push(model.state.status));
    model.request(9);
    model.request(0);
    pending[2].resolve(rows(model.state));
    await Promise.resolve();
    const current=model.state;
    assert.equal(current.status,'ready');
    pending[0].resolve([['old',0]]);
    pending[1].reject(Error('late'));
    await Promise.resolve();
    assert.equal(model.state,current);
    assert.deepEqual(events,['loading','loading','ready']);
    model.request(12);
    pending[3].reject(Error('offline'));
    await Promise.resolve();
    assert.equal(model.state.status,'error');
    assert.equal(model.state.error,'offline');
    stop();
    model.request(model.state.start);
    pending[4].resolve(rows(model.state));
    await Promise.resolve();
    assert.equal(model.state.grid.values[0][1],12);
    assert.deepEqual(events,['loading','loading','ready','loading','error']);
});

test('empty data, invalid inputs, malformed pages, no implicit write access',()=>{
    const empty=createWindowedGrid(columns,{...source,rowCount:0,load:()=>assert.fail()});
    assert.equal(empty.state.status,'empty');
    assert.throws(()=>empty.request(0),RangeError);
    for(const bad of [{rowCount:-1},{rowCount:1.5},{rowCount:2**53},{pageSize:0},{pageSize:Infinity},{load:null},{commit:1}])
        assert.throws(()=>createWindowedGrid(columns,{...source,...bad}),RangeError);
    assert.throws(()=>createWindowedGrid([columns[0],columns[0]],source),RangeError);
    const model=createWindowedGrid(columns,source);
    for(const r of [-1,1.5,1_000_000,NaN])assert.throws(()=>model.request(r),RangeError);
    model.state.grid.select(0,1);
    assert.throws(()=>model.state.grid.edit('unpersisted'),RangeError);
    for(const invalid of [null,[],new Array(3),[['x'],['y'],['z']],[[1,2],[3,4],[5,NaN]],[[1,2],[3,4],new Array(2)],[[1,2],[3,4],[5,{}]]]){
        const bad=createWindowedGrid(columns,{...source,load:()=>invalid});
        assert.equal(bad.state.status,'error');
        assert.match(bad.state.error,/DataGrid/);
    }
    let touched=false;
    const huge=new Array(1_000_000);
    Object.defineProperty(huge,0,{get(){touched=true;return ['x',1];}});
    assert.equal(createWindowedGrid(columns,{...source,load:()=>huge}).state.status,'error');
    assert.equal(touched,false);
    assert.equal(createWindowedGrid(columns,{...source,load(){throw Error('failure');}}).state.error,'failure');
});

test('resident grid keeps source coordinates under sort, pin, paste and undo',()=>{
    const g=createGrid(columns,[['b',1],['a',2]]);
    g.sort(1);g.pin(1,'left');g.reorder(1,0);g.select(0,0);
    assert.equal(g.paste('x')[0].row,1);
    assert.deepEqual(g.values,[['b',1],['x',2]]);
    assert.equal(g.undo()[0].row,1);
    assert.deepEqual(g.display,[['a',2],['b',1]]);
});
