import {test,expect} from 'inlay:test';

const rows=Array.from({length:180},(_,i)=>'Source line '+(i+1));
const original=rows.join('\n'), updated=['first insertion','second insertion',...rows].join('\n');
export function render(){
  const [mode,setMode]=useState<'split'|'unified'>('split');
  const [range,setRange]=useState('');
  return <Col cls="w-full h-full p-4 gap-2 bg-surface">
    <Button id="switch" onClick={()=>setMode('unified')}>Unified</Button>
    <Text id="range">{'lines:'+range}</Text>
    <DiffView width={690} height={320} oldText={original} newText={updated} mode={mode}
      revealLine={99} revealSide="old" onVisibleRangeChange={r=>setRange([r.oldStart,r.oldEnd,r.newStart,r.newEnd].join(','))}/>
  </Col>
}

test('locate an old source line and report both sides without polling', async t=>{
  for(const mode of ['split','unified']){
    if(mode==='unified') await t.click({id:'switch'});
    await t.settle();
    const [a,b,c,d]=(await t.get({id:'range'})).label.slice(6).split(',').map(Number);
    expect(a<=99 && b>=99 && a>0).toBeTruthy();
    expect([c,d]).toEqual([a+2,b+2]);
    expect((await t.frame(8)).eventCallbacks).toBe(0);
  }
});
