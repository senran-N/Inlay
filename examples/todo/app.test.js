import { test, expect } from "inlay:test";
export { render } from "./app.tsx";

test("add, filter, toggle, and clear completed tasks", async t => {
  const input = await t.expectInViewport({ id: "new-task" });
  const add = await t.expectInViewport({ id: "add-task" });
  expect(input.h).toBe(add.h);
  expect(input.x + input.w).toBeLessThan(add.x);
  for (const id of ["clear-done", "del-1", "del-2", "del-3"]) await t.expectInViewport({ id });
  await t.type({ id: "new-task" }, "Ship prebuilt CLI");
  await t.click({ id: "add-task" });
  expect((await t.find({ text: "Ship prebuilt CLI" })).found).toBeTruthy();

  await t.click({ id: "filter-done" });
  expect((await t.find({ text: "Install inlay-dev CLI" })).found).toBeTruthy();
  expect((await t.find({ text: "Ship prebuilt CLI" })).found).toBeFalsy();

  await t.click({ id: "filter-all" });
  await t.click({ id: "clear-done" });
  expect((await t.find({ text: "Install inlay-dev CLI" })).found).toBeFalsy();
  expect((await t.find({ text: "Ship prebuilt CLI" })).found).toBeTruthy();
});
