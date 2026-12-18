import {test, expect} from 'inlay:test';

export function render() {
  const [events, log] = useState('');
  return <Col cls="w-full h-full p-2">
    <Text id="log">{'events:' + events}</Text>
    {Array.from({length:48}, (_, i) => <Box id={'row'+i} key={i} height={12} width={160}
      onHover={over => log(old => old + (over ? '+' : '-') + i)}/>)}
  </Col>;
}

test('retained hover only dispatches edges across a long list of subscribers', async t => {
  for (const i of [0,32,47]) {
    const entered = await t.hover({id:'row'+i});
    const held = await t.frame(12);
    expect(entered.eventCallbacks + held.eventCallbacks).toBe(1);
    expect(held.idleJsTicks).toBe(0);
    await t.move(0,0);
    expect((await t.frame(12)).idleJsTicks).toBe(0);
  }
  expect((await t.get({id:'log'})).label).toBe('events:+0-0+32-32+47-47');
});
