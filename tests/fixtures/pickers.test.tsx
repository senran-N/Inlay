import {test, expect} from 'inlay:test';

export {render} from './pickers';

test('range, leap day, disabled interval and native month navigation', async t => {
  await t.click({id:'dates'});
  await t.click({text:'2024-02-26',role:'GridCell'});
  expect((await t.find({text:'Select a date range'})).found).toBeTruthy();
  await t.click({text:'2024-02-29',role:'GridCell'});
  expect((await t.find({text:'2024-02-29 / …'})).found).toBeTruthy();
  await t.click({text:'2024-02-24',role:'GridCell'});
  expect((await t.find({text:'2024-02-29 / …'})).found).toBeTruthy();
  await t.click({text:'2024-02-28',role:'GridCell'});
  expect((await t.find({text:'2024-02-28 / 2024-02-29'})).found).toBeTruthy();
  await t.click({id:'dates'});
  await t.click({text:'2024-02-29',role:'GridCell'});
  await t.key('ArrowRight');
  await t.key('Enter');
  expect((await t.find({text:'2024-02-29 / 2024-03-01'})).found).toBeTruthy();
  await t.click({id:'dates'});
  await t.key('PageUp');
  await t.key('PageUp');
  await t.key('Enter');
  await t.key('ArrowDown');
  await t.key('Enter');
  expect((await t.find({text:'2023-12-29 / 2024-01-05'})).found).toBeTruthy();
});

test('wall dates cross daylight-saving boundaries by civil day', async t => {
  await t.click({id:'dates'});
  const march = {text:'2024-03-09',role:'GridCell'};
  for (let i = 0; i < 4 && !(await t.find(march)).found; ++i)
    await t.click({text:'Next month',role:'Button'});
  await t.click(march);
  await t.key('ArrowRight');
  await t.key('Enter');
  expect((await t.find({text:'2024-03-09 / 2024-03-10'})).found).toBeTruthy();
  await t.click({id:'dates'});
  await t.click({text:'2024-03-10',role:'GridCell'});
  await t.key('ArrowRight');
  await t.key('Enter');
  expect((await t.find({text:'2024-03-10 / 2024-03-11'})).found).toBeTruthy();
});


test('segmented time wraps each field and submits by keyboard', async t => {
  await t.click({role:'SpinButton',text:'Hour'});
  await t.key('ArrowUp');
  await t.key('ArrowRight');
  await t.key('ArrowUp');
  await t.key('Enter');
  expect((await t.find({text:'Saved at 00:00'})).found).toBeTruthy();
  await t.key('ArrowDown');
  await t.key('Enter');
  expect((await t.find({text:'Saved at 00:59'})).found).toBeTruthy();
});

test('open calendar hover stays native', async t => {
  await t.click({id:'dates'});
  const dates = (await t.queryAll({role:'GridCell'})).filter(day => day.label.length === 10);
  expect(dates.length).toBeGreaterThan(20);
  await t.click({id:dates[10].id});
  await t.click({id:dates[14].id});
  await t.click({id:'dates'});
  for (let i = 3; i < dates.length; i += 4) {
    const stats = await t.scroll({id:dates[i].id}, 0, 0, 3);
    expect(stats.idleJsTicks).toBe(0);
    expect(stats.drawCalls).toBeLessThan(13);
  }
  expect((await t.frame(30)).idleJsTicks).toBe(0);
});
