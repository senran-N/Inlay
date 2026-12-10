import {test, expect} from 'inlay:test';
export {render} from './pickers';
test('narrow picker remains inside the bottom sheet and Escape returns to its trigger', async t => {
  await t.click({id:'dates'});
  await t.frame(90);
  const grid = await t.find({role:'grid'});
  expect(grid.found).toBeTruthy();
  expect(grid.bounds.w).toBeGreaterThan(350);
  expect(grid.bounds.y).toBeGreaterThan(280);
  expect(grid.bounds.y + grid.bounds.h).toBeLessThan(640);
  await t.click({role:'gridcell',text:'2024-02-27'});
  await t.click({role:'gridcell',text:'2024-02-29'});
  await t.frame(90);
  expect((await t.find({role:'grid'})).found).toBeFalsy();
  await t.key('Enter');
  await t.frame(90);
  expect((await t.find({role:'grid'})).found).toBeTruthy();
  await t.key('Escape');
  await t.frame(90);
  expect((await t.find({role:'grid'})).found).toBeFalsy();
  await t.key('Enter');
  await t.frame(90);
  expect((await t.find({role:'grid'})).found).toBeTruthy();
});

