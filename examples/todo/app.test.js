import { test, expect } from "inlay:test";
export { render } from "./app.tsx";

test("add, filter, toggle, and clear completed tasks", async t => {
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
