import { test, expect } from 'inlay:test';
export function render() {
  const [open, setOpen] = useState(false);
  return <Col cls="w-full h-full items-center justify-center">
    <Box focusable={false} onClick={() => setOpen(true)}><Text>Preview</Text></Box>
    <Row id="summary" role="group" ariaLabel="Summary" focusable><Text>Review changes</Text></Row>
    <Button id="open" onClick={() => setOpen(true)}>Continue</Button>
    <Modal headless open={open} onClose={() => setOpen(false)} cls="flex-col p-4 gap-3">
      <Text cls="type-heading">Confirm</Text>
      <Button id="close" onClick={() => setOpen(false)}>Close</Button>
    </Modal>
  </Col>;
}
test('a dialog obscures a still-in-viewport action', async t => {
  await t.key('Tab');
  expect((await t.get({id: 'summary'})).focused).toBeTruthy();
  await t.expectActionable({id: 'open'});
  await t.click({id: 'open'});
  const opened = await t.settle();
  expect(opened.animations).toBe(0);
  expect(opened.frames).toBeGreaterThan(1);
  await t.expectInViewport({id: 'open'});
  let reason = '';
  try { await t.expectActionable({id: 'open'}); } catch (e) { reason = String(e); }
  expect(reason).toContain('obscured');
  await t.expectActionable({id: 'close'});
  await t.click({id: 'close'});
  await t.settle();
  expect((await t.settle(2)).frames).toBe(2);
  await t.expectActionable({id: 'open'});
});
