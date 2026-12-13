import { test, expect } from "inlay:test";
export { render } from "./app.tsx";

test("increment, change step, decrement, and reset", async t => {
  expect((await t.find({ id: "count", text: "0" })).found).toBeTruthy();
  await t.click({ id: "inc" });
  expect((await t.find({ id: "count", text: "1" })).found).toBeTruthy();
  await t.click({ id: "step-5" });
  await t.hover({ id: "inc" });
  expect((await t.frame(32)).idleJsTicks).toBe(0);
  await t.expectInViewport({ role: "Tooltip", text: "Add 5" });
  await t.click({ id: "inc" });
  expect((await t.find({ id: "count", text: "6" })).found).toBeTruthy();
  await t.click({ id: "dec" });
  expect((await t.find({ id: "count", text: "1" })).found).toBeTruthy();
  await t.click({ id: "reset" });
  expect((await t.find({ id: "count", text: "0" })).found).toBeTruthy();
});
