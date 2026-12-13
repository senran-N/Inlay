import { test, expect } from "inlay:test";

const items = Array.from({ length: 30 }, (_, i) => "Item " + i);
const cities = Array.from({ length: 40 }, (_, i) => "City " + i);

export function render() {
  return (
    <Col cls="w-full h-full p-5 gap-4 bg-surface">
      <Select id="long" cls="w-full" items={items} defaultValue={26} />
      <Combobox id="search" cls="w-full" items={cities} />
    </Col>
  );
}

test("reveal a distant selection and keep the search editor in view", async t => {
  await t.click({ id: "long" });
  await t.frame(32);
  await t.expectInViewport({ role: "ListItem", text: "Item 26" });
  await t.key("End");
  await t.frame(36);
  await t.expectInViewport({ role: "ListItem", text: "Item 29" });
  await t.key("Enter");
  await t.frame(24);
  expect((await t.get({ id: "long" })).value).toBe("Item 29");

  await t.click({ id: "search" });
  await t.frame(24);
  const editor = (await t.queryAll()).find(n => n.focused);
  if (!editor) throw Error("Search did not get focus");
  const original = await t.expectInViewport({ id: editor.id });
  for (let i = 0; i < 20; i++) await t.key("ArrowDown");
  await t.frame(24);
  const city = await t.expectInViewport({ role: "ListItem", text: "City 20" });
  expect(city.y).toBeGreaterThan(original.y + original.h);
  expect((await t.get({ id: editor.id })).bounds.y).toBe(original.y);
  await t.type(null, "12");
  await t.frame(24);
  await t.expectInViewport({ role: "ListItem", text: "City 12" });
  await t.key("Enter");
  await t.frame(24);
  expect((await t.get({ id: "search" })).value).toBe("City 12");
});
