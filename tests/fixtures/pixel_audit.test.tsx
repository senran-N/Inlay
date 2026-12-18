import {test,expect} from 'inlay:test';

export function render(){
  const pale = '#dddddd';
  return <Col cls="w-full h-full p-4 gap-3 bg-surface">
    <Box bg="#ffffff" padding={8}><Text id="poor" fontSize={16} color={pale}>Save changes</Text></Box>
    <Box bg="#ffffff" padding={8}><Text id="good" fontSize={16} color="#333333">Save changes</Text></Box>
    <Button id="save" width={144}>Save changes</Button>
  </Col>
}

test('read actual glyph pixels, validate hit testing and target size',async t=>{
  await t.settle();
  const ratio=await t.contrast({id:'poor'});
  expect(ratio).toBeGreaterThan(1.3); expect(ratio).toBeLessThan(1.42);
  expect(await t.expectContrast({id:'good'})).toBeGreaterThan(10);
  await t.expectTarget({id:'save'});
});
