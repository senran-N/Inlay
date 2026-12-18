import {test,expect} from 'inlay:test';
export {render} from './app.tsx';

test('filter, review, inspect source and reset',async t=>{
  await t.settle();
  await t.expectTarget({id:'accept'});
  await t.type({id:'search'},'accent'); await t.settle();
  expect((await t.get({id:'current'})).label).toBe('强调色');
  await t.click({id:'accept'}); await t.settle();
  expect((await t.get({id:'progress'})).label).toBe('已确认 1 / 12');
  await t.click({role:'Tab',text:'代码'}); await t.settle();
  expect((await t.get({role:'Tab',text:'代码'})).selected).toBeTruthy();
  await t.click({id:'reset'}); await t.settle();
  await t.click({role:'Tab',text:'清单'}); await t.settle();
  await t.click({id:'accept'}); await t.settle();
  expect((await t.get({id:'progress'})).label).toBe('已确认 2 / 12');
});
