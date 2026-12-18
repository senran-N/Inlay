import {test,expect} from 'inlay:test';
export {render} from './app.tsx';

test('edit offline in two replicas then reconnect',async t=>{
  await t.settle();await t.click({id:'page1'});await t.settle();
  await t.click({id:'network'});await t.settle();
  await t.click({id:'draft0'});await t.key('Home',{ctrl:true});await t.type(null,'A');await t.settle();
  expect((await t.get({id:'consistency'})).label).toContain('有待合并');
  await t.click({id:'page2'});await t.settle();await t.click({id:'draft1'});
  await t.key('Home',{ctrl:true});await t.type(null,'B');await t.settle();
  await t.click({id:'network'});await t.settle();
  expect((await t.get({id:'consistency'})).label).toContain('内容一致');
  const value=(await t.get({id:'draft1'})).value;
  expect(value).toContain('A');expect(value).toContain('B');
  await t.click({id:'page1'});await t.settle();expect((await t.get({id:'draft0'})).value).toBe(value);
  expect((await t.frame(12)).idleJsTicks).toBe(0);
});