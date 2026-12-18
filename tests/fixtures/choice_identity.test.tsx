import {test, expect} from 'inlay:test';

export function render() {
  const [limit, setLimit] = useState(10);
  const [plan, setPlan] = useState('B');
  const [tab, setTab] = useState(1);
  const [mode, setMode] = useState('First');
  const [edits, setEdits] = useState(0);
  const [result, setResult] = useState('');
  return <Col cls="w-full h-full gap-2 p-4">
    <Form cls="w-full gap-2" onSubmit={d => setResult(String(d.level) + ':' + d.plan)}
          onInvalid={keys => setResult('invalid:' + keys.join(','))}>
      <Slider id="level" name="level" ariaLabel="Level" defaultValue={9} min={0} max={limit}
              step={3} onChange={() => setEdits(x => x + 1)} />
      <RadioGroup id="plans" name="plan" ariaLabel="Plan" items={plan === 'C' ? ['C','A','B'] : ['A','B','C']}
                  value={plan} onChange={setPlan} />
      <Tabs items={['One','Two']} value={tab} onChange={setTab}/>
      <ToggleGroup value={mode} items={mode === 'Second' ? ['Third','First','Second'] : ['First','Second','Third']} onChange={setMode}/>
      <Button id="submit" type="submit">Submit</Button>
    </Form>
    <Button id="shrink" onClick={() => setLimit(limit === 10 ? 3 : 10)}>Change range</Button>
    <Slider id="controlled" ariaLabel="Controlled" min={0} max={limit} value={9} step={1}
            onChange={() => setEdits(x => x + 1)}/>
    <Checkbox id="partial" indeterminate label="All"/>
    <Form onInvalid={keys => setResult('invalid:' + keys.join(','))} onSubmit={() => setResult('unexpected')}>
      <Checkbox required name="terms" label="Agree" id="terms"/>
      <RadioGroup name="kind" required items={[{value:'',label:'Choose one'},'Pro']}/>
      <Button type="submit" id="validate">Check required</Button>
    </Form>
    <Text id="result">{'result:'+result}</Text><Text id="edits">{'edits:'+edits}</Text>
    <Text id="mode">{'mode:'+mode}</Text>
  </Col>;
}

test('one stop per group, selected member owns focus across reorder', async t => {
  expect((await t.get({id:'partial'})).mixed).toBeTruthy();
  expect((await t.get({role:'RadioGroup',text:'Plan'})).found).toBeTruthy();
  await t.key('Tab');
  expect((await t.get({id:'level'})).focused).toBeTruthy();
  for (const [key,label] of [['ArrowRight','10.00'],['ArrowLeft','9.00'],['ArrowDown','6.00'],['ArrowUp','9.00']]) {
    await t.key(key); await t.settle();
    expect((await t.find({role:'StaticText',text:label})).found).toBeTruthy();
  }
  await t.key('Tab');
  expect((await t.get({role:'Radio',text:'B'})).focused).toBeTruthy();
  await t.key('ArrowDown'); await t.settle();
  const selected = await t.get({role:'Radio',text:'C'});
  expect(selected.focused && selected.checked && selected.selected).toBeTruthy();
  await t.key('Space'); await t.key('Tab');
  expect((await t.get({role:'Tab',text:'Two'})).focused).toBeTruthy();
  await t.key('ArrowLeft'); await t.key('Tab'); await t.key('ArrowRight'); await t.settle();
  expect((await t.get({role:'Button',text:'Second'})).focused).toBeTruthy();
  await t.key('Space'); await t.settle();
  expect((await t.get({id:'mode'})).label).toBe('mode:Second');
  await t.key('Tab',{shift:true});
  expect((await t.get({role:'Tab',text:'One'})).focused).toBeTruthy();
  await t.click({id:'shrink'}); await t.settle(); await t.click({id:'submit'});
  const level = await t.get({id:'level'});
  expect([level.minValue, level.valueNum, level.maxValue]).toEqual([0,3,3]);
  expect((await t.get({id:'result'})).label).toBe('result:3:C');
  expect((await t.get({id:'controlled'})).valueNum).toBe(3);
  await t.click({id:'shrink'}); await t.settle();
  expect((await t.get({id:'controlled'})).valueNum).toBe(9);
  expect((await t.get({id:'level'})).valueNum).toBe(3);
  expect((await t.get({id:'edits'})).label).toBe('edits:4');
  await t.click({role:'Radio',text:'Choose one'}); await t.click({id:'validate'}); await t.settle();
  expect((await t.get({id:'result'})).label).toBe('result:invalid:terms,kind');
  expect((await t.get({id:'terms'})).invalid).toBeTruthy();
  expect((await t.get({role:'Radio',text:'Choose one'})).invalid).toBeTruthy();
  expect((await t.frame(12)).idleJsTicks).toBe(0);
});