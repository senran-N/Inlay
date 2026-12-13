import { test, expect } from 'inlay:test';

export function render() {
  const [text, setText] = useState('');
  return <Input id="draft" ariaLabel="Draft" width={200} height={36} value={text} onChange={setText} />;
}

test('a new viewport has independent storage, focus and editor state', async t => {
  expect(localStorage.getItem('visited')).toBe(null);
  expect((await t.get({ id: 'draft' })).focused).toBeFalsy();
  localStorage.setItem('visited', 'yes');
  await t.type({ id: 'draft' }, 'First');
  const field = await t.get({ id: 'draft' });
  expect(field.focused).toBeTruthy();
  expect(field.value).toBe('First');
  expect(localStorage.getItem('visited')).toBe('yes');
});
