import { expect, open, test } from "nsh/test";
test("edit first table cell", async () => {
  const app = await open("./App.tsx");
  await app.waitFor("text:cell:Key");
  await app.press("id:edit");
  await app.waitFor("text:cell:xKey");
  await app.press("id:edit");
  await app.waitFor("text:cell:Key");
});