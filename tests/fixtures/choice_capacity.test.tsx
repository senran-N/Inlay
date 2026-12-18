import {test, expect} from 'inlay:test';

export function render() {
  return <Col cls="w-full h-full">
    <Checkbox id="first" label="First"/>
    {Array.from({length:1024}, (_, i) => <Checkbox key={i} label="Other"/>)}
  </Col>;
}

test('growing the control pool preserves an edited field across frames', async t => {
  await t.click({id:'first'});
  await t.frame(3);
  expect((await t.get({id:'first'})).checked).toBeTruthy();
});
