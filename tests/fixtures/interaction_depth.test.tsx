import {test, expect} from 'inlay:test';

export function render() {
  const [level, setLevel] = useState(50);
  const [ends, log] = useState('');
  const [plan, choose] = useState('B');
  const [tab, select] = useState(0);
  return <Col cls="w-full h-full bg-surface p-4 gap-2">
    <Slider id="level" ariaLabel="Volume" axis="vertical" width={64} height={200}
      min={0} max={100} step={1} value={level} onChange={setLevel} onChangeEnd={n=>log(v=>v+':'+n)}/>
    <Text id="commits">{'ended'+ends}</Text>
    <Button id="before">Before</Button>
    <RadioGroup id="plan" ariaLabel="Plan" value={plan} onChange={choose}
      items={['A','B',{label:'C',value:'C',disabled:plan==='C'}]}/>
    <Button id="after">After</Button>
    <Text id="current">{'plan='+plan}</Text>
    <Tabs axis="vertical" width={150} variant="underline" items={['Files','History']}
      value={tab} onChange={i=>select(Number(i.toFixed()))}/>
  </Col>
}

test('commit once per key and vertical drag, retain group position without submitting', async t=>{
  await t.key('Tab');
  await t.key('PageUp'); await t.settle();
  expect((await t.get({id:'commits'})).label).toBe('ended:60');
  await t.key('PageDown'); await t.settle();
  expect((await t.get({id:'commits'})).label).toBe('ended:60:50');
  await t.drag({id:'level'}, [.5,.55], [.5,0]); await t.settle();
  expect((await t.get({id:'level'})).valueNum).toBe(100);
  await t.key('End'); await t.settle();
  expect((await t.get({id:'commits'})).label).toBe('ended:60:50:100');
  await t.key('Tab'); await t.key('Tab'); await t.key('ArrowDown'); await t.settle();
  expect((await t.get({id:'current'})).label).toBe('plan=C');
  await t.key('Tab'); expect((await t.get({id:'after'})).focused).toBeTruthy();
  await t.key('Tab',{shift:true}); await t.key('Tab',{shift:true});
  expect((await t.get({id:'before'})).focused).toBeTruthy();
  await t.key('Tab'); await t.key('Tab'); await t.key('Tab'); await t.key('ArrowDown'); await t.settle();
  const files = await t.get({role:'Tab',text:'Files'}), history = await t.get({role:'Tab',text:'History'});
  expect(history.selected && history.focused).toBeTruthy();
  expect(history.bounds.y).toBeGreaterThan(files.bounds.y);
});
