import {test,expect} from 'inlay:test';
const columns=[{key:'id',title:'ID',width:112,fixed:true,numeric:true},
  ...Array.from({length:10},(_,i)=>({key:'c'+i,title:'Detail '+i,width:165}))];
const rows=Array.from({length:80},(_,i)=>[80-i,...columns.slice(1).map(c=>c.title+' / '+i)]);
export function render(){
  const [cell,select]=useState('');
  return <Col cls="w-full h-full p-4 gap-3 bg-surface">
    <Text id="cell">{'selected:'+cell}</Text>
    <Table id="data" columns={columns} rows={rows} width={460} height={300} sortColumn={0}
      onCellClick={c=>select(c.row+':'+c.column+':'+c.key)}/>
  </Col>
}
test('frozen cell keeps its source row and column across horizontal scroll',async t=>{
  await t.settle();
  expect((await t.find({role:'StaticText',text:'Detail 9 / 79'})).found).toBeFalsy();
  const first=await t.get({role:'StaticText',text:'Detail 0 / 79'});
  const id=(await t.queryAll({role:'StaticText',text:'1'})).find(n=>n.label==='1');
  if(!id) throw Error('missing first row');
  await t.click({id:first.id}); await t.settle();
  expect((await t.get({id:'cell'})).label).toBe('selected:79:1:c0');
  await t.scroll({id:'data'},-1,0,3); await t.settle();
  const frozen=await t.get({id:id.id});
  expect(Math.abs(frozen.bounds.x-id.bounds.x)).toBeLessThan(1);
  const detail=await t.find({id:first.id});
  expect(!detail.found || detail.bounds.x<first.bounds.x-1).toBeTruthy();
  await t.click({id:id.id}); await t.settle();
  expect((await t.get({id:'cell'})).label).toBe('selected:79:0:id');
  await t.scroll({id:'data'},-15,0,6); await t.settle();
  const last=await t.get({role:'StaticText',text:'Detail 9 / 79'});
  expect(last.bounds.x).toBeLessThan(470);
  await t.click({id:last.id}); await t.settle();
  expect((await t.get({id:'cell'})).label).toBe('selected:79:10:c9');
  expect((await t.find({role:'StaticText',text:'Detail 0 / 79'})).found).toBeFalsy();
});
