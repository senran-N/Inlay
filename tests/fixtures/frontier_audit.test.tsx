import {test,expect} from 'inlay:test';
export function render(){
  const [count,add]=useState(0);
  const color='#dddddd';
  return <Col cls="p-4 gap-3 bg-surface w-full h-full">
    <Button id="go" width={128} onClick={()=>add(count+1)}>Apply</Button>
    <Text id="count">{'Applied '+count}</Text>
    <Box padding={8} bg="#101012"><Text id="pale" bg="#ffffff" color={color} fontSize={20}>Check sample 8888</Text></Box>
  </Col>
}
test('collect independent findings and replay a JSON interaction sequence',async t=>{
  await t.settle();
  const issues=await t.audit([{query:{id:'go'},minSize:100},{query:{id:'pale'},contrast:4.5},{query:{id:'absent'}}]);
  expect(issues.map(i=>i.code)).toEqual(['size','contrast','missing']);
  const ratio=await t.contrast({id:'pale'});
  expect(ratio).toBeGreaterThan(1.3);expect(ratio).toBeLessThan(1.42);
  const steps=await t.record(async r=>{
    await r.expectAudit([{query:{id:'go'},minSize:24}]);
    await r.click({id:'go'}); await r.settle();
  });
  expect((await t.get({id:'count'})).label).toBe('Applied 1');
  await t.replay(JSON.parse(JSON.stringify(steps)));
  expect((await t.get({id:'count'})).label).toBe('Applied 2');
  let failure='';
  try {await t.replay([['settle'],['click',{id:'absent'}]]);} catch(e){failure=String(e);}
  expect(failure).toContain('step 2 click');
});
