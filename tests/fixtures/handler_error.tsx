import {test} from 'inlay:test';
export function render() {
  return <Button id="trigger" onClick={() => { throw new Error('handler-marker'); }}>Trigger</Button>;
}
test('retain callback error', async t => { await t.click({id:'trigger'}); });
