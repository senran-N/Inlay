import { test, expect } from "inlay:test";

export function render() {
  const [edges, setEdges] = useState("");
  return (
    <Col cls="w-full h-full bg-surface p-6 gap-4">
      <Text cls="type-heading text-fg">Actions</Text>
      <Row cls="gap-3 items-center">
        <Button id="save" variant="ghost" icon="plus" tooltip="Save changes">Save</Button>
        <Tooltip tip="保存文件并导出副本"><Button id="copy" icon="copy">Copy</Button></Tooltip>
        <Button id="empty" tooltip="   " variant="ghost">Empty</Button>
      </Row>
      <Box id="observed" width={160} height={40} onHover={inside => setEdges(old => old + (inside ? '+' : '-'))}>
        <Text id="edges">{'edges:' + edges}</Text>
      </Box>
    </Col>
  );
}

test("hover is native, delayed, anchored and dismissible", async t => {
  await t.key("Tab");
  await t.frame(2);
  await t.expectInViewport({role: "Tooltip", text: "Save changes"});
  await t.key("Tab");
  await t.frame(2);
  await t.expectInViewport({role: "Tooltip", text: "保存文件并导出副本"});
  await t.click({id: "empty"});
  await t.hover({id: "save"});
  expect((await t.find({role: "Tooltip"})).found).toBeFalsy();
  await t.hover({id: "copy"});
  expect((await t.frame(32)).idleJsTicks).toBe(0);
  const tip = await t.expectInViewport({role: "Tooltip", text: "保存文件并导出副本"});
  const button = await t.expectInViewport({id: "copy"});
  expect(tip.y).toBeGreaterThan(button.y + button.h);
  await t.key("Escape");
  expect((await t.find({role: "Tooltip"})).found).toBeFalsy();
  await t.hover({id: "empty"});
  await t.frame(32);
  expect((await t.find({role: "Tooltip"})).found).toBeFalsy();
  await t.move(0, 0);
  await t.hover({id: "save"});
  await t.frame(32);
  await t.expectInViewport({role: "Tooltip", text: "Save changes"});
});

test("subscribed hover dispatches transitions and stays idle while held", async t => {
  // Dismiss the previous test's tooltip before targeting the row beneath it.
  await t.move(0,0); await t.settle();
  await t.hover({id:'observed'});
  await t.settle();
  expect((await t.get({id:'edges'})).label).toBe('edges:+');
  expect((await t.frame(24)).idleJsTicks).toBe(0);
  await t.move(0,0); await t.settle();
  expect((await t.get({id:'edges'})).label).toBe('edges:+-');
  expect((await t.frame(24)).idleJsTicks).toBe(0);
});
