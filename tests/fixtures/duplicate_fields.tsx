import {test} from 'inlay:test';
export function render() {
  return <Form onSubmit={() => { throw new Error('lossy submit'); }}>
    <Input name="address" ariaLabel="Home" defaultValue="Shanghai"/>
    <Input name="address" ariaLabel="Work" defaultValue="Berlin"/>
    <Button id="submit" type="submit">Submit</Button>
  </Form>;
}
test('reject ambiguous form submission', async t => { await t.click({id:'submit'}); });
