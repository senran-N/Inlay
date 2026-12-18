import {test,expect} from 'inlay:test';

export function render(){
  const [price,setPrice]=useState<[number,number]>([20,80]);
  const [ends,log]=useState('');
  const [sent,submit]=useState('');
  return <Col cls="w-full h-full p-4 gap-3 bg-surface">
    <Form onSubmit={v=>submit(JSON.stringify(v.price))} cls="gap-3">
      <Slider range id="price" ariaLabel="Price range" name="price" lowerLabel="Floor" upperLabel="Ceiling"
        value={price} min={0} max={100} step={1} width={340} height={52}
        onChange={setPrice} onChangeEnd={v=>log(s=>s+';'+v.join(','))}/>
      <Button id="send" type="submit">Apply</Button>
    </Form>
    <Text id="ends">{'ended'+ends}</Text><Text id="sent">{'sent'+sent}</Text>
  </Col>
}
test('two keyboard stops, no crossover, nearest thumb drag, typed submission',async t=>{
  await t.settle();
  const lo={role:'Slider',text:'Floor'}, hi={role:'Slider',text:'Ceiling'};
  expect((await t.get(lo)).maxValue).toBe(80);
  expect((await t.get(hi)).minValue).toBe(20);
  await t.key('Tab'); await t.key('PageUp'); await t.settle();
  expect((await t.get(lo)).valueNum).toBe(30);
  await t.key('Tab'); await t.key('Home'); await t.settle();
  expect((await t.get(hi)).valueNum).toBe(30);
  await t.key('End'); await t.settle();
  expect((await t.get(hi)).valueNum).toBe(100);
  await t.drag({id:'price'},[.99,.7],[.7,.7]); await t.settle();
  const ceiling=(await t.get(hi)).valueNum!;
  expect(ceiling>65 && ceiling<75).toBeTruthy();
  expect((await t.get({id:'ends'})).label).toBe('ended;30,80;30,30;30,100;30,'+ceiling);
  await t.click({id:'send'}); await t.settle();
  expect((await t.get({id:'sent'})).label).toBe('sent[30,'+ceiling+']');
});
