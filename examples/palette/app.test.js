import { test, expect } from "inlay:test";
export { render } from "./app.tsx";

test("filter colors, then clear the search", async t => {
  const field = await t.expectInViewport({id: "filter"});
  const clear = await t.expectInViewport({id: "clear"});
  expect(field.x + field.w).toBeLessThan(clear.x);
  await t.type({id: "filter"}, "mOsS");
  expect((await t.find({text: "Moss", role: "StaticText"})).found).toBeTruthy();
  expect((await t.find({text: "Apricot", role: "StaticText"})).found).toBeFalsy();
  await t.click({id: "clear"});
  expect((await t.find({text: "Apricot", role: "StaticText"})).found).toBeTruthy();
});
