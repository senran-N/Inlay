import {createGrid,DataGrid,readTSV} from 'inlay:grid';
import {test,expect} from 'inlay:test';
const grid=createGrid([
  {key:'name',width:130}, {key:'status',width:115,type:'select',options:['New','Sent'],fixed:'right'},
  {key:'id',width:97,fixed:'left',readOnly:true},{key:'qty',width:100,type:'number',min:1},
  {key:'due',width:135,type:'date'}, {key:'city',width:131}, {key:'note',width:138}
],Array.from({length:70},(_,i)=>['Name-'+i,'New','ID-'+i,i+1,'2026-03-12','Paris','End-'+i]));
export function render(){
 const [log,set]=useState('');
 return <Col cls="w-full h-full bg-surface p-4 gap-3">
   <DataGrid id="sheet" model={grid} width={550} height={330} reorderable onChange={c=>set(c[0].key+':'+c[0].value)}/>
   <Text id="log">{'edit:'+log}</Text>
 </Col>
}
test('quoted TSV, additive regions, atomic validation, source mapping and history',async()=>{
 const m=createGrid([{key:'a'},{key:'b',type:'number',min:0},{key:'date',type:'date'}],[['a',1,'2024-01-01'],['b',2,'2024-01-02']]);
 const values=m.values;
 let error='';try{m.paste('new\t9\t2023-02-29')}catch(e){error=String(e)}
 expect(error).toContain('invalid date');expect(m.values).toEqual(values);
 m.paste('"x\tA"\t5\n"y\nB"\t6');m.select(1,1,true);
 expect(readTSV(m.copy())).toEqual([['x\tA','5'],['y\nB','6']]);
 m.undo();expect(m.values).toEqual(values);m.redo();expect(m.values[1][1]).toBe(6);
 m.select(0,0);m.select(1,0,false,true);expect(m.ranges.length).toBe(2);m.paste('x');expect(m.values[1][0]).toBe('x');
 m.sort(1,true);m.reorder(1,0);m.select(0,0);expect(m.edit(12)[0].row).toBe(1);expect(m.values[1][1]).toBe(12);
 m.pin(0,'right');expect(m.columns[2].key).toBe('b');
});
test('fixed edges, keyboard range, validated edit, commit, cancel and undo',async t=>{
 await t.settle();
 const left=await t.get({role:'StaticText',text:'ID-0'});
 const right=await t.get({role:'StaticText',text:'New'});
 if(!(right.bounds.x>405&&right.bounds.x<560))throw Error(JSON.stringify(right));
 await t.scroll({id:'sheet'},-6,0,5);await t.settle();
 for(const item of [left,right])expect(Math.abs((await t.get({id:item.id})).bounds.x-item.bounds.x)).toBeLessThan(2);
 await t.click({id:right.id});await t.settle();expect(grid.active.column).toBe(6);
 await t.key('Home');await t.key('ArrowRight');await t.key('ArrowDown',{shift:true});await t.settle();
 expect(grid.ranges).toEqual([{top:0,bottom:1,left:1,right:1}]);
 await t.key('F2');await t.settle();await t.key('a',{primary:true});await t.type(null,'Revised');await t.key('Enter');await t.settle();
 expect((await t.get({id:'log'})).label).toBe('edit:name:Revised');
 await t.click({id:'sheet-undo'});await t.settle();expect(grid.values[1][0]).toBe('Name-1');
 await t.click({id:'sheet-redo'});await t.settle();expect(grid.values[1][0]).toBe('Revised');
 await t.click({id:'sheet-edit'});await t.settle();await t.key('Escape');await t.settle();
 expect((await t.find({id:'sheet-editor'})).found).toBeFalsy();
 await t.click({id:left.id});await t.click({role:'StaticText',text:'Name-2'},{shift:true});await t.settle();
 expect(grid.ranges).toEqual([{top:0,bottom:2,left:0,right:1}]);
 await t.click({id:right.id},{primary:true});await t.settle();expect(grid.ranges.length).toBe(2);
 await t.click({role:'StaticText',text:'Name-2'},{double:true});await t.settle();
 expect((await t.find({id:'sheet-editor'})).found).toBeTruthy();await t.click({id:'sheet-cancel'});await t.settle();
 const sheet=await t.get({id:'sheet'});
 const position=(n:typeof sheet):[number,number]=>[(n.bounds.x-sheet.bounds.x+9)/(sheet.bounds.w-1),(n.bounds.y-sheet.bounds.y+6)/(sheet.bounds.h-1)];
 const start=position(await t.get({role:'StaticText',text:'Name-0'}));
 const end=position(await t.get({role:'StaticText',text:'4'}));
 await t.drag({id:'sheet'},start,end,9);await t.settle();expect(grid.ranges).toEqual([{top:0,bottom:3,left:1,right:2}]);
 await t.click({role:'StaticText',text:'Name-0'});await t.key('c',{primary:true});await t.key('ArrowDown');await t.key('v',{primary:true});await t.settle();
 expect(grid.values[1][0]).toBe('Name-0');await t.key('z',{primary:true});await t.settle();expect(grid.values[1][0]).toBe('Revised');
 await t.key('ArrowRight');await t.key('F2');await t.settle();await t.key('a',{primary:true});await t.type(null,'0');await t.key('Enter');await t.settle();
 expect((await t.get({id:'sheet-error'})).label).toContain('invalid number');expect(grid.values[1][3]).toBe(2);
 await t.click({id:'sheet-cancel'});await t.settle();
 await t.click({id:right.id},{double:true});await t.settle();
 await t.click({id:'sheet-editor'});await t.key('ArrowDown');await t.key('Enter');await t.settle();
 await t.click({id:'sheet-apply'});await t.settle();expect(grid.values[0][1]).toBe('Sent');
 await t.click({id:'sheet-pin'});await t.settle();expect(grid.columns[6].fixed).toBe(false);
 await t.click({id:'sheet-pin'});await t.settle();expect(grid.columns[1].key).toBe('status');
 await t.click({id:'sheet-pin'});await t.settle();expect(grid.columns[6].fixed).toBe('right');
 await t.click({role:'StaticText',text:'Name-0'});await t.key('End',{primary:true});await t.settle();expect(grid.active).toEqual({row:69,column:6});
 expect((await t.find({role:'StaticText',text:'ID-69'})).found).toBeTruthy();
 await t.key('Home',{primary:true});await t.settle();

 await t.click({role:'StaticText',text:'2026-03-12'},{double:true});await t.settle();
 await t.click({id:'sheet-editor'});await t.settle();
 const days=(await t.queryAll({role:'GridCell'})).filter(n=>n.label.length===10&&!n.disabled&&n.label!=='2026-03-12');
 expect(days.length).toBeGreaterThan(12);await t.click({id:days[10].id});await t.settle();
 await t.click({id:'sheet-apply'});await t.settle();expect(grid.values[0][4]).toBe(days[10].label);
 await t.click({id:'sheet-sort'});await t.settle();expect(grid.value).toBe(days[10].label);
 await t.drag({id:'sheet-order'},[.22,.5],[.58,.5],12);await t.settle();
 expect(grid.columns[1].key).toBe('qty');expect(grid.value).toBe(days[10].label);
});
