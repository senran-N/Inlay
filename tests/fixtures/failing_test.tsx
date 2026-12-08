import {test, expect} from 'inlay:test';

test('reports the failing assertion', () => {
  expect('actual').toBe('expected');
});
