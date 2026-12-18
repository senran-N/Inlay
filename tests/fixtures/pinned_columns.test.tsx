import {test,expect} from 'inlay:test';
export function render(){
 const [log,set]=useState('');
 return <Col cls="w-full h-full p-4 gap-2 bg-surface">
   <Table id="raw" width={480} height={240} sortColumn={2} activeRow={1} activeColumn={2}
    cellRanges={[{top:1,bottom:1,left:0,right:1},{top:1,bottom:1,left:3,right:3}]}
    columns={[{key:'r',fixed:'right',width:98},{key:'text',width:360},{key:'sort',numeric:true,width:145},
      {key:'l',fixed:'left',width:105},{key:'more',width:320}]}
    rows={[["Right-B","B",2,"Left-B","Long-B"],["Right-A","A",1,"Left-A","Long-A"]]}
    onCellClick={cell=>set(cell.row+':'+cell.column+':'+cell.key)}/>
   <Text id="raw-log">{'raw:'+log}</Text>
 </Col>;
}

test('unprojected Table groups nonadjacent pins without losing sorted source coordinates',async t=>{
 await t.settle();
 const l=await t.get({role:'StaticText',text:'Left-A'}),r=await t.get({role:'StaticText',text:'Right-A'});
 expect(l.bounds.x).toBeLessThan(120);expect(r.bounds.x).toBeGreaterThan(350);
 await t.click({id:l.id});await t.settle();expect((await t.get({id:'raw-log'})).label).toBe('raw:1:3:l');
 await t.scroll({id:'raw'},-18,0,4);await t.settle();
 expect(Math.abs((await t.get({id:r.id})).bounds.x-r.bounds.x)).toBeLessThan(1);
 await t.click({id:r.id});await t.settle();expect((await t.get({id:'raw-log'})).label).toBe('raw:1:0:r');
});
