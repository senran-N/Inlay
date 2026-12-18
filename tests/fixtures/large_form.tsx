import {test} from 'inlay:test';
export function render() {
  const large = 'x'.repeat(16384);
  return <Form onSubmit={() => { throw Error('unexpected submission'); }}>
    <Button type="submit" id="submit">Save</Button>
    {Array.from({length:17}, (_, i) => <RadioGroup key={i} name={'f'+i} value={large} items={[{label:'Yes',value:large}]}/>)}
  </Form>;
}
test('large form diagnostics', async t => { await t.click({id:'submit'}); });
