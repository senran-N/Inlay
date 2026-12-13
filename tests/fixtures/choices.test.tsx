import { test, expect } from "inlay:test";

const three = ["One", { label: "Blocked", disabled: true }, "Three"];
const longName = "简体中文 · 工作区的默认显示语言与日期和时间格式（跟随系统设置）";

export function render() {
  const [open, setOpen] = useState(false);
  const [page, setPage] = useState(2);
  const [tab, setTab] = useState(0);
  const [mode, setMode] = useState("List");
  return (
    <Col cls="w-full h-full p-5 gap-3 bg-surface">
      <Text id="section" cls="type-heading text-fg">偏好设置</Text>
      <Select id="language" ariaLabel="显示语言" aria-describedby="section" size="sm" cls="w-full" defaultValue="system">
        <Option id="system" value="system" label={longName} />
        <Option id="locked" value="locked" label="暂不可用" disabled />
        <Option id="english" value="en" label="English" />
      </Select>
      <Select id="page" ariaLabel="Page" cls="w-full" open={open} onOpenChange={setOpen}
        items={three} value={page} onChange={setPage} />
      <Combobox id="city" ariaLabel="City" cls="w-full" size="lg" items={["成都", "杭州", "上海"]} />
      <Tabs cls="w-full" size="sm" items={three} value={tab} onChange={setTab} />
      <ToggleGroup cls="w-full" value={mode} items={["List", { label: "Grid", disabled: true }, "Board"]} onChange={setMode} />
      <RadioGroup orientation="horizontal" defaultValue="Left" items={["Left", "Right"]} />
      <Row cls="items-center gap-3">
        <Checkbox id="check" size="sm" label="自动更新" />
        <Switch id="sync" size="lg" ariaLabel="云同步" defaultChecked />
        <Button id="apply" size="sm">应用</Button>
      </Row>
      <Slider id="scale" size="lg" ariaLabel="界面缩放" showValue={false} defaultValue={0.4} />
    </Col>
  );
}

test("keyboard, pointer and accessibility agree on the current choice", async t => {
  const small = await t.expectInViewport({ id: "language", role: "ComboBox" });
  const large = await t.expectInViewport({ id: "city" });
  expect((await t.get({ id: "language" })).value).toBe(longName);
  expect((await t.get({ id: "language" })).label).toBe("显示语言 - 偏好设置");
  expect((await t.expectInViewport({ id: "check" })).h).toBe(small.h);
  expect((await t.expectInViewport({ id: "apply" })).h).toBe(small.h);
  expect((await t.expectInViewport({ id: "sync" })).h).toBe(large.h);
  expect(large.h).toBeGreaterThan(small.h);
  expect((await t.expectInViewport({ id: "scale" })).h).toBe(large.h);
  await t.key("Tab");
  await t.key("Enter");
  await t.frame(24);
  expect((await t.get({ id: "language" })).expanded).toBeTruthy();
  await t.expectInViewport({ id: "system", role: "ListItem" });
  expect((await t.get({ id: "locked" })).disabled).toBeTruthy();
  await t.hover({ id: "system" });
  await t.key("ArrowDown");
  expect((await t.frame(18)).idleJsTicks).toBe(0);
  expect((await t.get({ id: "english" })).focused).toBeTruthy();
  await t.key("Enter");
  await t.frame(24);
  expect((await t.get({ id: "language" })).value).toBe("English");
  expect((await t.get({ id: "language" })).focused).toBeTruthy();
  await t.key("ArrowUp");
  await t.frame(24);
  expect((await t.get({ id: "english" })).focused).toBeTruthy();
  await t.key("Home");
  await t.key("Escape");
  await t.frame(24);
  expect((await t.get({ id: "language" })).value).toBe("English");
  expect((await t.get({ id: "language" })).focused).toBeTruthy();

  await t.key("Tab");
  await t.key("Enter");
  await t.frame(24);
  expect((await t.get({ role: "ListItem", text: "Three" })).focused).toBeTruthy();
  await t.key("ArrowUp");
  await t.key("Enter");
  await t.frame(24);
  expect((await t.get({ id: "page" })).value).toBe("One");
  await t.click({ id: "city" });
  await t.frame(24);
  await t.type(null, "州");
  await t.key("Enter");
  await t.frame(24);
  expect((await t.get({ id: "city" })).value).toBe("杭州");
  await t.click({ role: "Tab", text: "One" });
  await t.key("ArrowRight");
  expect((await t.get({ role: "Tab", text: "Three" })).selected).toBeTruthy();
  await t.click({ role: "Button", text: "List" });
  await t.key("ArrowRight");
  expect((await t.get({ role: "Button", text: "Board" })).selected).toBeTruthy();
  await t.click({ role: "Button", text: "Left" });
  await t.key("End");
  expect((await t.get({ role: "Button", text: "Right" })).selected).toBeTruthy();
  await t.click({ id: "check" });
  await t.click({ id: "sync" });
  expect((await t.get({ id: "check" })).checked).toBeTruthy();
  expect((await t.get({ id: "sync" })).checked).toBeFalsy();
  expect((await t.frame(36)).idleJsTicks).toBe(0);
});
