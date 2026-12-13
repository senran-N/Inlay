import { test, expect } from "inlay:test";
export { render } from "./app.tsx";

test("the queue stays actionable and the guide remains reachable", async t => {
  const before = await t.expectInViewport({ id: "add-task-btn" });
  const search = await t.expectInViewport({ id: "task-filter" });
  await t.expectInViewport({ id: "cycle-status-btn" });
  expect(search.h).toBe(before.h);
  expect(search.x + search.w).toBeLessThan(before.x);
  await t.click({ id: "add-task-btn" });
  expect((await t.find({ text: "INL-140 · Queued" })).found).toBeTruthy();
  await t.click({ id: "cycle-status-btn" });
  expect((await t.find({ text: "INL-140 · In Review" })).found).toBeTruthy();
  const toggle = await t.find({ id: "guide-toggle" });
  if (toggle.found) {
    await t.click({ id: "guide-toggle" });
    expect((await t.find({ id: "persisted-note" })).found).toBeTruthy();
    await t.click({ id: "guide-toggle" });
  } else {
    expect((await t.find({ id: "persisted-note" })).found).toBeTruthy();
  }
  expect((await t.find({ id: "add-task-btn" })).found).toBeTruthy();
});
